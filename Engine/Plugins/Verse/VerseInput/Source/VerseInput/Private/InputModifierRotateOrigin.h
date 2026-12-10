// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InputModifiers.h"

#include "InputModifierRotateOrigin.generated.h"

/**
 * Input modifier that pairs the rotate axis with the gesture's origin in screen-space centimeters.
 *
 * Output is a 3-axis value:
 *   X = rotation delta in degrees since the previous frame, wrapped to [-180, 180]. The Gesture_Rotate
 *       key reports the running total since gesture start; this modifier differences it. X is 0 while the
 *       fingers are held still, until the gesture is recognized and on any frame the finger pair changes.
 *       Do not follow this with Scale By Delta Time.
 *   Y = rotate origin horizontal position in screen-space centimeters
 *   Z = rotate origin vertical position in screen-space centimeters
 *
 * When bCacheRotateOrigin is true (default), Y and Z are sampled once when the gesture begins
 * and held constant for the gesture's duration, giving a stable pivot point for rotate-around-point
 * and similar interactions. When false, Y and Z update every frame to track the live midpoint
 * between the two touch fingers.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "(Verse Input) Rotate Origin"))
class UInputModifierRotateOrigin final : public UInputModifier
{
	GENERATED_BODY()

public:
	/**
	 * When true, the screen-space rotate origin (Y, Z) is sampled once when the gesture begins
	 * and held for its duration. When false, it updates every frame to the live finger midpoint.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Settings)
	bool bCacheRotateOrigin = true;

protected:
	virtual FInputActionValue ModifyRaw_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue CurrentValue, float DeltaTime) override;
	virtual void ReceiveModifierReinstanced_Implementation(const UInputModifier* OldModifier) override;

private:
	/** True while two or more touches are down. */
	bool bGestureActive = false;

	/** Gesture_Rotate value from the previous frame, used as the baseline for the next delta. */
	float LastAngleDegrees = 0.0f;

	/** Bit per ETouchIndex of the two touches tracked on the previous frame; a change means the finger pair changed. */
	uint32 LastTouchPairMask = 0;

	/** True once Gesture_Rotate has reported a nonzero value this gesture. Latched, because the total can return to 0. */
	bool bWasRotateRecognized = false;

	/** Screen-space rotate origin (Y, Z) held for the gesture when bCacheRotateOrigin is true. */
	FVector CachedOriginCm = FVector::ZeroVector;
};
