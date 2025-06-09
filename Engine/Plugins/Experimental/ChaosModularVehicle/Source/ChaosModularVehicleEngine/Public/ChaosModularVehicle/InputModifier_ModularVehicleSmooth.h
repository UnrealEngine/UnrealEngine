// Copyright Epic Games, Inc. All Rights Reserved.

 #pragma once

#include "CoreMinimal.h"
#include "InputModifiers.h"
#include "InputActionValue.h"
#include "InputModifier_ModularVehicleSmooth.generated.h"

/**
 * UInputModifier_ModularVehicleSmooth
 *
 * Add this as a Modifier on any float‐based Action (e.g. “Steer”) to get a
 * smoother, “lagged” feel. To match the behaviour of the OG chaos vehicle plugin
 */
UCLASS(BlueprintType, meta = (DisplayName = "Modular Vehicle Smooth Modifier"))
class CHAOSMODULARVEHICLEENGINE_API UInputModifier_ModularVehicleSmooth : public UInputModifier
{
	GENERATED_BODY()

public:
	/**
	 * How quickly to “catch up” to the raw input.
	 * Higher numbers = snappier response; lower = more lag/smoothing.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Smoothing")
	float RiseRate = 10.0f;

protected:
	virtual FInputActionValue ModifyRaw_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue CurrentValue, float DeltaTime) override;

	float PreviousValue = 0.0f;
};