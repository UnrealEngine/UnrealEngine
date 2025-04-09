// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "MoverSimulation.generated.h"

class UMoverBlackboard;

/**
* WIP Base class for a Mover simulation.
* The simulation is intended to be the thing that updates the Mover
* state and should be safe to run on an async thread
*/
UCLASS(BlueprintType)
class MOVER_API UMoverSimulation : public UObject
{
	GENERATED_BODY()

public:
	UMoverSimulation();

	UFUNCTION(BlueprintPure, Category = Mover)
	const UMoverBlackboard* GetBlackboard() const;

	UFUNCTION(BlueprintPure, Category = Mover)
	UMoverBlackboard* GetBlackboard_Mutable();

protected:
	UPROPERTY(Transient)
	TObjectPtr<UMoverBlackboard> Blackboard = nullptr;
};