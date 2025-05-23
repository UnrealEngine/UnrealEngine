// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosMover/ChaosMovementModeTransition.h"

#include "ChaosPathedMovementReachedEndTransition.generated.h"

// Transition checking if an ongiong pathed movement mode has reached the end of the path
UCLASS(Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class CHAOSMOVER_API UChaosPathedMovementReachedEndTransition : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UChaosPathedMovementReachedEndTransition(const FObjectInitializer& ObjectInitializer);

	virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	virtual void Trigger_Implementation(const FSimulationTickParams& Params) override;

	/** Name of movement mode to transition to when the pathed movement has reached the end of the path */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Parameters)
	FName TransitionToMode;
};