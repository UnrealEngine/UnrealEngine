// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateTreeInstanceData.h"
#include "UObject/Object.h"

#include "StateTreeSimulationContext.generated.h"

namespace UE::StateTree::Editor::Simulation
{

/**
 * Holds the runtime state for a StateTree editor simulation.
 */
UCLASS()
class USimulationContext : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FStateTreeInstanceData InstanceData;
};

} //namespace UE::StateTree::Editor::Simulation
