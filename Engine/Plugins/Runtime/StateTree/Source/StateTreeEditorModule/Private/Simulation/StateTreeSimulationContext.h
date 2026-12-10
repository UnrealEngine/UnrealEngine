// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
