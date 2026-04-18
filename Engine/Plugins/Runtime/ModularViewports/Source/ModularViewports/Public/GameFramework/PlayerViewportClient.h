// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayViewportClient.h"

class ULocalPlayer;
class FSceneViewFamilyContext;

#define UE_API MODULARVIEWPORTS_API

namespace UE
{
	/** A Viewport Client that renders a single ULocalPlayer using their camera manager.
	 * 
	 * Halfway between FCameraViewportClient (raw camera, no input) and UGameViewportClient (all players, split-screen).
	 * Routes input to the player's controller.
	 */
	class FPlayerViewportClient : public FGameplayViewportClient
	{
		TWeakObjectPtr<ULocalPlayer> Player;
		bool bFilterInputByPlayer;

	public:
		UE_API FPlayerViewportClient(TWeakObjectPtr<ULocalPlayer> InPlayer);

		const TWeakObjectPtr<ULocalPlayer>& GetLocalPlayer() const
		{
			return Player;
		}

		/** When true, gamepad input from devices assigned to other players is ignored.
		 * Mouse, keyboard, and touch input always passes through regardless of this setting.
		 */
		void SetFilterInputByPlayer(bool bFilter)
		{
			bFilterInputByPlayer = bFilter;
		}

		bool GetFilterInputByPlayer() const
		{
			return bFilterInputByPlayer;
		}

		// FViewportClient interface
		virtual UWorld* GetWorld() const override;
		virtual void Draw(FViewport* Viewport, FCanvas* Canvas) override;
		virtual EMouseCursor::Type GetCursor(FViewport* Viewport, int32 X, int32 Y) override;
		virtual bool RequiresUncapturedAxisInput() const override;
		virtual void LostFocus(FViewport* Viewport) override;
		virtual bool InputKey(const FInputKeyEventArgs& EventArgs) override;
		virtual bool InputAxis(const FInputKeyEventArgs& Args) override;
		virtual bool InputTouch(FViewport* const Viewport, const FTouchId TouchId, const ETouchType::Type Type, const FVector2D& TouchLocation, const float Force, const uint64 Timestamp) override;
		virtual bool InputMotion(FViewport* Viewport, const FInputDeviceId DeviceId, const FVector& Tilt, const FVector& RotationRate, const FVector& Gravity, const FVector& Acceleration, const uint64 Timestamp) override;
		virtual bool InputGesture(FViewport* Viewport, const FInputDeviceId DeviceId, EGestureEvent GestureType, EGesturePhase GesturePhase, const FVector2D& GestureDelta, bool bIsDirectionInvertedFromDevice, const uint64 Timestamp) override;
		// ~FViewportClient interface
	};
}

#undef UE_API
