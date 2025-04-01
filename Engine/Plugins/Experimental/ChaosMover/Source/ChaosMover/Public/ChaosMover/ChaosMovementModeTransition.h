// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MovementModeTransition.h"

#include "ChaosMovementModeTransition.generated.h"

class UChaosMoverSimulation;

/**
 * Base class for all Chaos movement mode transitions
 */
UCLASS(Abstract, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class CHAOSMOVER_API UChaosMovementModeTransition : public UBaseMovementModeTransition
{
	GENERATED_BODY()

public:
	UChaosMovementModeTransition(const FObjectInitializer& ObjectInitializer);

	UFUNCTION(BlueprintPure, Category = ChaosMover)
	const UChaosMoverSimulation* GetSimulation() const
	{
		return Simulation;
	}

	void SetSimulation(UChaosMoverSimulation* InSimulation)
	{
		Simulation = InSimulation;
	}

protected:
	UChaosMoverSimulation* Simulation;
};