// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MovementMode.h"

#include "ChaosMovementMode.generated.h"

class UChaosMoverSimulation;

/**
 * Base class for all Chaos movement modes
 */
UCLASS(Abstract, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class CHAOSMOVER_API UChaosMovementMode : public UBaseMovementMode
{
	GENERATED_BODY()

public:
	UChaosMovementMode(const FObjectInitializer& ObjectInitializer);

	UFUNCTION(BlueprintPure, Category = ChaosMover)
	const UChaosMoverSimulation* GetSimulation() const
	{
		return Simulation;
	}

	void SetSimulation(UChaosMoverSimulation* InSimulation);

protected:
	UChaosMoverSimulation* Simulation;
};