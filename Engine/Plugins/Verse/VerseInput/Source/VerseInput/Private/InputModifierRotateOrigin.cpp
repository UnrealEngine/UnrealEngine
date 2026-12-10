// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputModifierRotateOrigin.h"
#include "Engine/UserInterfaceSettings.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "SpatialMath/VerseScreenCoords.h"

namespace
{
	float GetViewportDPIScale(const APlayerController* PlayerController)
	{
		if (!PlayerController)
		{
			return 1.0f;
		}
		int32 ViewportSizeX = 0;
		int32 ViewportSizeY = 0;
		PlayerController->GetViewportSize(ViewportSizeX, ViewportSizeY);
		return GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(FIntPoint(ViewportSizeX, ViewportSizeY));
	}
}

FInputActionValue UInputModifierRotateOrigin::ModifyRaw_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue CurrentValue, float DeltaTime)
{
	// An earlier modifier in the stack could hand us a non-finite value. It is not a real angle, so the frame
	// outputs no rotation and leaves the stored baseline untouched.
	const float CurrentAngleDegrees = CurrentValue.Get<float>();
	const bool bAngleValid = FMath::IsFinite(CurrentAngleDegrees);

	// Scan every slot, not just the first two: a rotate outlives the pair changing, so Touch1 may be free.
	const APlayerController* PC = PlayerInput->GetOuterAPlayerController();
	FVector2D DownPositions[2] = { FVector2D::ZeroVector, FVector2D::ZeroVector };
	int32 NumDown = 0;
	uint32 TouchPairMask = 0;
	if (PC)
	{
		for (int32 TouchIndex = ETouchIndex::Touch1; TouchIndex <= ETouchIndex::Touch10 && NumDown < 2; ++TouchIndex)
		{
			float TouchX = 0.0f;
			float TouchY = 0.0f;
			bool bTouchDown = false;
			PC->GetInputTouchState(static_cast<ETouchIndex::Type>(TouchIndex), TouchX, TouchY, bTouchDown);
			if (bTouchDown)
			{
				TouchPairMask |= 1u << TouchIndex;
				DownPositions[NumDown++] = FVector2D(TouchX, TouchY);
			}
		}
	}

	// A steady rotate legitimately reports a nonzero cumulative angle, so touch state has to mark the boundary.
	if (NumDown < 2)
	{
		bGestureActive = false;
		LastAngleDegrees = 0.0f;
		LastTouchPairMask = 0;
		bWasRotateRecognized = false;
		CachedOriginCm = FVector::ZeroVector;
		return FInputActionValue(FVector::ZeroVector);
	}

	const bool bGestureJustStarted = !bGestureActive;
	bGestureActive = true;

	// Gesture_Rotate is the running total since gesture start, so difference it. Some recognizers (the legacy
	// one measures touch slots 0 and 1) can step that total when the finger pair changes. That step is not a
	// rotation, so rebase on any pair change; recognizers that stay continuous lose one frame of delta.
	// Recognition latches on the first nonzero value and clears only when the touch count drops below 2: the
	// total can legitimately return to exactly 0 mid-gesture, and the fallback recognizer withholds its value
	// until the rotation slop is exceeded.
	const bool bRotateRecognized = bWasRotateRecognized || (bAngleValid && CurrentAngleDegrees != 0.0f);
	const bool bContinuous = bAngleValid && bWasRotateRecognized && bRotateRecognized && TouchPairMask == LastTouchPairMask;

	// The legacy recognizer clamps its angle to [0, 360), so crossing the seam produces a ~360 degree jump.
	// FindDeltaAngleDegrees wraps without looping, unlike UnwindDegrees, which never terminates on huge values.
	const float DeltaDegrees = bContinuous ? FMath::FindDeltaAngleDegrees(LastAngleDegrees, CurrentAngleDegrees) : 0.0f;

	if (bAngleValid)
	{
		LastAngleDegrees = CurrentAngleDegrees;
	}
	LastTouchPairMask = TouchPairMask;
	bWasRotateRecognized = bRotateRecognized;

	if (bGestureJustStarted || !bCacheRotateOrigin)
	{
		// Two fingers down implies PC was valid, so sampling the midpoint here is safe.
		const FVector2D Midpoint = (DownPositions[0] + DownPositions[1]) * 0.5f;
		const float DPIScale = GetViewportDPIScale(PC);
		const FVVector3 CmPos = VerseScreenCoords::PixelsToCm(Midpoint, DPIScale);
		CachedOriginCm = VerseSpatialMath::ToScalarFVector(CmPos);
	}

	return FInputActionValue(FVector(DeltaDegrees, CachedOriginCm.Y, CachedOriginCm.Z));
}

// Preserve in-flight gesture state across reinstancing so a mid-rotate reload doesn't re-anchor the origin.
void UInputModifierRotateOrigin::ReceiveModifierReinstanced_Implementation(const UInputModifier* OldModifier)
{
	if (const UInputModifierRotateOrigin* Old = Cast<UInputModifierRotateOrigin>(OldModifier))
	{
		bGestureActive = Old->bGestureActive;
		LastAngleDegrees = Old->LastAngleDegrees;
		LastTouchPairMask = Old->LastTouchPairMask;
		bWasRotateRecognized = Old->bWasRotateRecognized;
		CachedOriginCm = Old->CachedOriginCm;
	}
}
