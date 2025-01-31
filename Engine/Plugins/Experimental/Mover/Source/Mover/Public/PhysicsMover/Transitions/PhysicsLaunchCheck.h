// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MovementModeTransition.h"
#include "PhysicsLaunchCheck.generated.h"

/**
 * Transition that handles launching based on input for a physics-based character
 */
UCLASS(Blueprintable, BlueprintType)
class MOVER_API UPhysicsLaunchCheck : public UBaseMovementModeTransition
{
	GENERATED_BODY()

public:
	UPhysicsLaunchCheck(const class FObjectInitializer& ObjectInitializer);

	virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	virtual void Trigger_Implementation(const FSimulationTickParams& Params) override;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif // WITH_EDITOR

	/**
	Optional: Name of movement mode to transition to when launch is activated.
	If set to None launching will not change the current mode
	*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Parameters)
	FName TransitionToMode;
};