// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameFramework/PlayerViewportClient.h"
#include "ViewportFunctions.h"
#include "CanvasTypes.h"
#include "InputKeyEventArgs.h"
#include "UnrealClient.h"
#include "SceneView.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/InputSettings.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"

namespace UE::PlayerViewportClient
{
	namespace
	{
		TUniquePtr<FSceneViewFamilyContext> BuildViewFamily(FViewport& Viewport, ULocalPlayer& Player, UWorld& World)
		{
			using namespace UE::Engine;

			TUniquePtr<FSceneViewFamilyContext> ViewFamily = MakeGameplayViewFamily(Viewport, World);

			// Use full viewport for this player regardless of any split-screen layout.
			FVector ViewLocation;
			FRotator ViewRotation;
			FSceneView* View = Player.CalcSceneView(ViewFamily.Get(), ViewLocation, ViewRotation, &Viewport,
				FVector2D::ZeroVector, FVector2D(1.0, 1.0));

			if (!View)
			{
				return nullptr;
			}

			Player.LastViewLocation = ViewLocation;

			return ViewFamily;
		}

		/** Returns true if DeviceId is assigned to a platform user different from Player's.
		 * Returns false if the device is unassigned.
		 */
		bool IsDeviceFromDifferentUser(const ULocalPlayer& Player, FInputDeviceId DeviceId)
		{
			IPlatformInputDeviceMapper& DeviceMapper = IPlatformInputDeviceMapper::Get();
			const FPlatformUserId DeviceUser = DeviceMapper.GetUserForInputDevice(DeviceId);
			if (!DeviceUser.IsValid())
			{
				return false; // Device not assigned to any player, accept it.
			}

			return DeviceUser != Player.GetPlatformUserId();
		}
	}
}

namespace UE
{
	using namespace Engine;
	using namespace PlayerViewportClient;

	FPlayerViewportClient::FPlayerViewportClient(TWeakObjectPtr<ULocalPlayer> InPlayer)
		: Player(InPlayer)
		, bFilterInputByPlayer(false)
	{
	}

	UWorld* FPlayerViewportClient::GetWorld() const
	{
		if (ULocalPlayer* PlayerPtr = Player.Get())
		{
			if (APlayerController* Controller = PlayerPtr->PlayerController)
			{
				return Controller->GetWorld();
			}
		}
		return nullptr;
	}

	void FPlayerViewportClient::Draw(FViewport* Viewport, FCanvas* Canvas)
	{
		check(Viewport);
		check(Canvas);

		ULocalPlayer* PlayerPtr = Player.Get();
		if (!PlayerPtr)
		{
			return;
		}
		APlayerController* Controller = PlayerPtr->PlayerController;
		if (!Controller)
		{
			return;
		}
		UWorld* World = Controller->GetWorld();
		if (!World)
		{
			return;
		}

		if (const TUniquePtr<FSceneViewFamilyContext> ViewFamily = BuildViewFamily(*Viewport, *PlayerPtr, *World))
		{
			for (const FSceneView* const View : ViewFamily->Views)
			{
				AddStreamingViewInfo(*World, *View);
			}
			World->LastRenderTime = World->GetTimeSeconds();
			TryRenderViewFamily(*ViewFamily, *Canvas);
		}

		// Propagate camera cut to the viewport for temporal effects (TAA, motion vectors).
		if (APlayerCameraManager* CameraManager = Controller->PlayerCameraManager)
		{
			Viewport->SetCameraCut(CameraManager->bGameCameraCutThisFrame);
			CameraManager->bGameCameraCutThisFrame = false;
		}
	}

	EMouseCursor::Type FPlayerViewportClient::GetCursor(FViewport* Viewport, int32 X, int32 Y)
	{
		if (Player.IsValid() && Player->PlayerController)
		{
			return Player->PlayerController->GetMouseCursor();
		}
		return FViewportClient::GetCursor(Viewport, X, Y);
	}

	bool FPlayerViewportClient::RequiresUncapturedAxisInput() const
	{
		if (Player.IsValid() && Player->PlayerController)
		{
			return Player->PlayerController->ShouldShowMouseCursor();
		}
		return false;
	}

	void FPlayerViewportClient::LostFocus(FViewport* Viewport)
	{
		if (!Player.IsValid() || !Player->PlayerController)
		{
			return;
		}

		const bool bShouldFlush = GetDefault<UInputSettings>()->bShouldFlushPressedKeysOnViewportFocusLost
			|| Player->PlayerController->ShouldFlushKeysWhenViewportFocusChanges();
		if (bShouldFlush)
		{
			Player->PlayerController->FlushPressedKeys();
		}
	}

	bool FPlayerViewportClient::InputKey(const FInputKeyEventArgs& EventArgs)
	{
		// Only filter gamepad keys. Mouse and keyboard can't be associated with one player or another by device ID.  If this is desired, you should
		// re-route input to the viewport you want at the Slate level of abstraction, or to the Controller you want by subclassing this Viewport
		// Client and overriding this function.
		if (EventArgs.IsGamepad() && bFilterInputByPlayer && Player.IsValid() && IsDeviceFromDifferentUser(*Player, EventArgs.InputDevice))
		{
			return false;
		}

		if (Player.IsValid() && Player->PlayerController)
		{
			const bool bResult = Player->PlayerController->InputKey(EventArgs);

			// Mouse buttons are always considered consumed by the viewport.
			if (!bResult && EventArgs.Key.IsMouseButton())
			{
				return true;
			}
			return bResult;
		}
		return false;
	}

	bool FPlayerViewportClient::InputAxis(const FInputKeyEventArgs& Args)
	{
		// Only filter gamepad axes. Mouse and keyboard axes can't be associated with one player or another by device ID.  If this is desired, you
		// should re-route input to the viewport you want at the Slate level of abstraction, or to the Controller you want by subclassing this
		// Viewport Client and overriding this function.
		if (Args.IsGamepad() && bFilterInputByPlayer && Player.IsValid() && IsDeviceFromDifferentUser(*Player, Args.InputDevice))
		{
			return false;
		}

		if (Player.IsValid() && Player->PlayerController)
		{
			return Player->PlayerController->InputKey(Args);
		}
		return false;
	}

	bool FPlayerViewportClient::InputTouch(
		FViewport* const InViewport,
		const FTouchId TouchId,
		const ETouchType::Type Type,
		const FVector2D& TouchLocation,
		const float Force,
		const uint64 Timestamp)
	{
		// Don't consult device ID, as we shouldn't have device A associated with Player A sending touches to viewport B in the first place (touching
		// sets focus, determines receiver at Slate Application level).
		if (Player.IsValid() && Player->PlayerController)
		{
			return Player->PlayerController->InputTouch(TouchId, Type, TouchLocation, Force, Timestamp);
		}
		return false;
	}

	bool FPlayerViewportClient::InputMotion(
		FViewport* InViewport,
		const FInputDeviceId DeviceId,
		const FVector& Tilt,
		const FVector& RotationRate,
		const FVector& Gravity,
		const FVector& Acceleration,
		const uint64 Timestamp)
	{
		if (bFilterInputByPlayer && Player.IsValid() && IsDeviceFromDifferentUser(*Player, DeviceId))
		{
			return false;
		}

		if (Player.IsValid() && Player->PlayerController)
		{
			return Player->PlayerController->InputMotion(DeviceId, Tilt, RotationRate, Gravity, Acceleration, Timestamp);
		}
		return false;
	}

	bool FPlayerViewportClient::InputGesture(
		FViewport* InViewport,
		const FInputDeviceId DeviceId,
		EGestureEvent GestureType,
		EGesturePhase GesturePhase,
		const FVector2D& GestureDelta,
		bool bIsDirectionInvertedFromDevice,
		const uint64 Timestamp)
	{
		// Don't consult device ID, as we shouldn't have device A associated with Player A sending touches to viewport B in the first place (touching
		// sets focus, determines receiver at Slate Application level).
		if (Player.IsValid() && Player->PlayerController)
		{
			return Player->PlayerController->InputGesture(DeviceId, GestureType, GesturePhase, GestureDelta, bIsDirectionInvertedFromDevice, Timestamp);
		}
		return false;
	}

} // namespace UE
