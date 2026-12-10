// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InputModifiers.h"

#include "InputModifierPinchDelta.generated.h"

class APlayerController;

/**
 * Input modifier that pairs the pinch axis with the gesture's origin in screen-space centimeters.
 *
 * Output is a 3-axis value:
 *   X = pinch delta as a log ratio (negative = pinching in, positive = spreading out)
 *   Y = pinch origin horizontal position in screen-space centimeters
 *   Z = pinch origin vertical position in screen-space centimeters
 *
 * When bCachePinchOrigin is true (default), Y and Z are sampled once when the gesture begins
 * and held constant for the gesture's duration, giving a stable anchor point for zoom-to-point
 * and similar interactions. When false, Y and Z update every frame to track the live midpoint
 * between the two touch fingers.
 *
 * X is already per-sample, so do not follow this with Scale By Delta Time.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "(Verse Input) Pinch Delta"))
class UInputModifierPinchDelta final : public UInputModifier
{
	GENERATED_BODY()

	bool bGestureActive = false;
	FVector CachedOriginCm = FVector::ZeroVector;

public:
	/**
	 * When true, the screen-space pinch origin (Y, Z) is sampled once when the gesture begins
	 * and held for its duration. When false, it updates every frame to the live finger midpoint.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Settings)
	bool bCachePinchOrigin = true;

protected:
	virtual FInputActionValue ModifyRaw_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue CurrentValue, float DeltaTime) override;
	virtual void ReceiveModifierReinstanced_Implementation(const UInputModifier* OldModifier) override;

private:
	static float GetViewportDPIScale(const APlayerController* PC);
};
