// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputModifierPinchDelta.h"
#include "Engine/UserInterfaceSettings.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "SpatialMath/VerseScreenCoords.h"

FInputActionValue UInputModifierPinchDelta::ModifyRaw_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue CurrentValue, float DeltaTime)
{
	const float Current = CurrentValue.Get<float>();

	// Scan every slot, not just the first two: a pinch outlives the pair changing, so Touch1 may be free.
	const APlayerController* PC = PlayerInput->GetOuterAPlayerController();
	FVector2D DownPositions[2] = { FVector2D::ZeroVector, FVector2D::ZeroVector };
	int32 NumDown = 0;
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
				DownPositions[NumDown++] = FVector2D(TouchX, TouchY);
			}
		}
	}

	// A steady pinch legitimately reports 0.0, so touch state has to mark the boundary.
	if (NumDown < 2)
	{
		bGestureActive = false;
		CachedOriginCm = FVector::ZeroVector;
		return FInputActionValue(FVector::ZeroVector);
	}

	const bool bGestureJustStarted = !bGestureActive;
	bGestureActive = true;

	if (bGestureJustStarted || !bCachePinchOrigin)
	{
		// Two fingers down implies PC was valid, so sampling the midpoint here is safe.
		const FVector2D Midpoint = (DownPositions[0] + DownPositions[1]) * 0.5f;
		const float DPIScale = GetViewportDPIScale(PC);
		const FVVector3 CmPos = VerseScreenCoords::PixelsToCm(Midpoint, DPIScale);
		CachedOriginCm = VerseSpatialMath::ToScalarFVector(CmPos);
	}

	// The axis arrives already differentiated, so pass it through rather than differencing again.
	return FInputActionValue(FVector(Current, CachedOriginCm.Y, CachedOriginCm.Z));
}

// Preserve in-flight gesture state across reinstancing so a mid-pinch reload doesn't re-anchor the origin.
void UInputModifierPinchDelta::ReceiveModifierReinstanced_Implementation(const UInputModifier* OldModifier)
{
	if (const UInputModifierPinchDelta* Old = Cast<UInputModifierPinchDelta>(OldModifier))
	{
		bGestureActive = Old->bGestureActive;
		CachedOriginCm = Old->CachedOriginCm;
	}
}

float UInputModifierPinchDelta::GetViewportDPIScale(const APlayerController* PC)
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
