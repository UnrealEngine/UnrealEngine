// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DefaultMovementSet/Modes/WalkingMode.h"
#include "SpringWalkingMode.generated.h"

#define UE_API MOVER_API

/**
 * A walking mode that uses a critically damped spring for translation and rotation.
 * The strength of the critically damped spring is set via smoothing times (separate for translation and rotation)
 */
UCLASS(BlueprintType)
class USpringWalkingMode : public UWalkingMode
{
	GENERATED_BODY()

public:
	UE_API virtual void GenerateMove_Implementation(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	UE_API virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;

protected:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mover|Spring Settings")
	float VelocitySmoothingTime = 0.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mover|Spring Settings")
	float FacingSmoothingTime = 0.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mover|Spring Settings")
	// Below this speed we set velocity to 0
	float VelocityDeadzoneThreshold = 0.1f;
};

#undef UE_API
