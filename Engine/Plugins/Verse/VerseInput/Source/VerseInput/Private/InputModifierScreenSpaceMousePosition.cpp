// Copyright Epic Games, Inc. All Rights Reserved.

#include "InputModifierScreenSpaceMousePosition.h"

#include "Application/SlateApplicationBase.h"
#include "CoreGlobals.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/UserInterfaceSettings.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/PlayerController.h"
#include "Input/CommonAnalogCursor.h"
#include "Input/CommonUIActionRouterBase.h"
#include "Slate/SceneViewport.h"
#include "SpatialMath/VerseScreenCoords.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"

namespace
{
	TSharedPtr<FCommonAnalogCursor> GetAnalogCursor(const ULocalPlayer* LocalPlayer)
	{
		const UCommonUIActionRouterBase* ActionRouter = LocalPlayer ? LocalPlayer->GetSubsystem<UCommonUIActionRouterBase>() : nullptr;
		return ActionRouter ? ActionRouter->GetCommonAnalogCursor() : nullptr;
	}

	// True while the CommonUI virtual pointer is shown. This deliberately does not use IsUsingVirtualPointer(), which also
	// requires the active input type to be Gamepad or Touch: the stick moves the pointer regardless of input type, and
	// the input type is not reliable here (in Shipping builds Touch is not treated as a supported input on desktop, and
	// real mouse or trackpad events switch it to MouseAndKeyboard). The Slate cursor tracks a real mouse as well, so
	// preferring it while the pointer is shown is safe.
	bool IsVirtualPointerShown(const ULocalPlayer* LocalPlayer)
	{
		const TSharedPtr<FCommonAnalogCursor> AnalogCursor = GetAnalogCursor(LocalPlayer);
		return AnalogCursor.IsValid() && AnalogCursor->IsVirtualPointerEnabled();
	}
}

FInputActionValue UInputModifierScreenSpaceMousePosition::ModifyRaw_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue CurrentValue, float DeltaTime)
{
	if (!CurrentValue.IsNonZero())
	{
		// Without this guard the modifier would output a non-zero cursor every frame.
		// The trigger would see the action as continuously active and
		// the Started event would fire once at init instead of on every click.
		LastValidPixelPos.Reset();
		return CurrentValue;
	}

	const APlayerController* PC = PlayerInput->GetOuterAPlayerController();
	const ULocalPlayer* LocalPlayer = PC ? Cast<ULocalPlayer>(PC->Player) : nullptr;
	FViewport* Viewport = LocalPlayer && LocalPlayer->ViewportClient ? LocalPlayer->ViewportClient->Viewport : nullptr;

	const FIntPoint ViewportSize = Viewport ? Viewport->GetSizeXY() : FIntPoint::ZeroValue;

	TOptional<FIntPoint> ResolvedPixelPos;
	if (Viewport)
	{
		// The analog (virtual) cursor moves the Slate cursor directly, and stick actions generate no pointer event.
		// FSlateApplicationBase is used because it is exported by SlateCore, which this module already links.
		auto TryGetSlateCursorPixelPos = [LocalPlayer, &ViewportSize]() -> TOptional<FIntPoint>
		{
			if (ViewportSize.X <= 0 || ViewportSize.Y <= 0 || !FSlateApplicationBase::IsInitialized())
			{
				return TOptional<FIntPoint>();
			}

			const TSharedPtr<SViewport> ViewportWidget = LocalPlayer->ViewportClient->GetGameViewportWidget();
			if (!ViewportWidget.IsValid())
			{
				return TOptional<FIntPoint>();
			}

			const FGeometry ViewportGeometry = ViewportWidget->GetPaintSpaceGeometry();
			const FVector2D LocalSize = ViewportGeometry.GetLocalSize();
			if (LocalSize.X <= 0.0 || LocalSize.Y <= 0.0)
			{
				return TOptional<FIntPoint>();
			}

			const FVector2D CursorPos = FVector2D(FSlateApplicationBase::Get().GetCursorPos());
			const FVector2D LocalPos = ViewportGeometry.AbsoluteToLocal(CursorPos);
			if (LocalPos.X < 0.0 || LocalPos.Y < 0.0 || LocalPos.X > LocalSize.X || LocalPos.Y > LocalSize.Y)
			{
				return TOptional<FIntPoint>();
			}

			// The virtual pointer is clamped to the viewport edge, where the position equals the size exactly.
			// Rounding that gives ViewportSize rather than ViewportSize - 1, so clamp instead of rejecting it.
			return FIntPoint(
				FMath::Clamp(FMath::RoundToInt32(LocalPos.X * ViewportSize.X / LocalSize.X), 0, ViewportSize.X - 1),
				FMath::Clamp(FMath::RoundToInt32(LocalPos.Y * ViewportSize.Y / LocalSize.Y), 0, ViewportSize.Y - 1));
		};

		// While the CommonUI virtual pointer is shown the Slate cursor is the pointer, and the viewport's cached mouse
		// position is only refreshed by pointer events, so it goes stale (e.g. after alt-tab or when the pointer first
		// appears). Plain gamepad play, where CommonUI is not showing a pointer, stays on the original path.
		const bool bPreferSlateCursor = IsVirtualPointerShown(LocalPlayer);
		if (bPreferSlateCursor)
		{
			ResolvedPixelPos = TryGetSlateCursorPixelPos();
		}

		if (!ResolvedPixelPos.IsSet())
		{
			// More direct call than PC->GetMousePosition to avoid IsMouseAttached, VirtualPointer could provide a position even if no physical mouse is attached
			FIntPoint MousePos;
			Viewport->GetMousePos(MousePos);
			if (IsPositionWithinViewport(MousePos, ViewportSize))
			{
				ResolvedPixelPos = MousePos;
			}
			else
			{
				// GetMousePos can report -1,-1 or an off-viewport point, so fall back to this frame's captured pointer position.
				FIntPoint CapturedPos;
				uint64 CapturedFrameCounter = 0;
				if (Viewport->GetLastPointerEventCursorPos(CapturedPos, CapturedFrameCounter)
					&& CapturedFrameCounter == GFrameCounter
					&& IsPositionWithinViewport(CapturedPos, ViewportSize))
				{
					ResolvedPixelPos = CapturedPos;
				}
			}
		}

		// Gamepad-only with no pointer event yet: the viewport's cached position can still be -1,-1 (e.g. mobile preview on PC).
		if (!ResolvedPixelPos.IsSet() && !bPreferSlateCursor)
		{
			ResolvedPixelPos = TryGetSlateCursorPixelPos();
		}
	}

	if (ResolvedPixelPos.IsSet())
	{
		LastValidPixelPos = ResolvedPixelPos;
	}
	else if (LastValidPixelPos.IsSet() && IsPositionWithinViewport(*LastValidPixelPos, ViewportSize))
	{
		// Re-checked because the viewport may have resized or gone away since this was captured.
		ResolvedPixelPos = LastValidPixelPos;
	}
	else
	{
		// Zero rather than CurrentValue: the raw input value is not a cm position, but downstream reads it as one (UE-389261).
		return FInputActionValue(FVector::ZeroVector);
	}

	const float DPIScale = GetViewportDPIScale(PC);

	// Convert raw pixels to Scene Graph UI centimeters. CmPos is a Verse vector3 with
	// {Forward=0, Left=+mouseX_cm, Up=-mouseY_cm}. Up is negated so "upward on screen is positive",
	// matching the convention used by verse::player's ProjectWorldToViewport / DeprojectViewportToWorld.
	const FVVector3 CmPos = VerseScreenCoords::PixelsToCm(FVector2D(*ResolvedPixelPos), DPIScale);

	// Treat this as a scalar input value
	return FInputActionValue(VerseSpatialMath::ToScalarFVector(CmPos));
}

void UInputModifierScreenSpaceMousePosition::ReceiveModifierReinstanced_Implementation(const UInputModifier* OldModifier)
{
	// OnModifierReinstanced never passes null.
	LastValidPixelPos = CastChecked<UInputModifierScreenSpaceMousePosition>(OldModifier)->LastValidPixelPos;
}

bool UInputModifierScreenSpaceMousePosition::IsPositionWithinViewport(const FIntPoint& Position, const FIntPoint& ViewportSize)
{
	return Position.X >= 0 && Position.Y >= 0 && Position.X < ViewportSize.X && Position.Y < ViewportSize.Y;
}

float UInputModifierScreenSpaceMousePosition::GetViewportDPIScale(const APlayerController* PC)
{
	if (!PC)
	{
		return 1.0f;
	}
	int32 ViewportSizeX = 0;
	int32 ViewportSizeY = 0;
	PC->GetViewportSize(ViewportSizeX, ViewportSizeY);
	return GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(FIntPoint(ViewportSizeX, ViewportSizeY));
}
