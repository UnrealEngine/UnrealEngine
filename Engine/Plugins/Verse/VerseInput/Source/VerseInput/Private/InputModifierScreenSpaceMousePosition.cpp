// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputModifierScreenSpaceMousePosition.h"

#include "Application/SlateApplicationBase.h"
#include "CoreGlobals.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/UserInterfaceSettings.h"
#include "EnhancedPlayerInput.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Slate/SceneViewport.h"
#include "SpatialMath/VerseScreenCoords.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"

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

			// Tick-space geometry is in desktop space like the cursor. Paint-space is window-local, so it only matches
			// the cursor when the window sits at the desktop origin and rejects it everywhere else.
			const FGeometry ViewportGeometry = ViewportWidget->GetTickSpaceGeometry();
			const FVector2f LocalSize = ViewportGeometry.GetLocalSize();
			if (LocalSize.X <= 0.0 || LocalSize.Y <= 0.0)
			{
				return TOptional<FIntPoint>();
			}

			const FVector2f CursorPos = FVector2f(FSlateApplicationBase::Get().GetCursorPos());
			const FVector2f LocalPos =ViewportGeometry.AbsoluteToLocal(CursorPos);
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

		// The viewport's cached mouse position is only refreshed by pointer events, so it goes stale while the Slate
		// cursor moves without one: when CommonUI's virtual pointer is driven by the stick (it marks that by setting the
		// cursor to Custom, which is why a controller defaulting to Custom is excluded), and in fake-touch mode (Mobile
		// Preview), which drops every buttonless mouse move. Plain gamepad play stays on the original path.
		const bool bPreferSlateCursor = (FSlateApplication::IsInitialized() && FSlateApplication::Get().IsFakingTouchEvents())
			|| (PC->CurrentMouseCursor == EMouseCursor::Custom && PC->DefaultMouseCursor != EMouseCursor::Custom);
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
