// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ActorComponent.h"
#include "SimulationLifetimeComponent.generated.h"

class ULevel;
class UWorld;

namespace verse { class simulation_entity; }

UCLASS(MinimalAPI)
class USimulationLifetimeComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	virtual verse::simulation_entity* GetActiveSimulationEntity(const FVector& InLocation)
	{
		return nullptr;
	}

	virtual verse::simulation_entity* GetActiveSimulationEntity(const AActor* InActor)
	{
		return nullptr;
	}

	virtual verse::simulation_entity* GetActiveSimulationEntity(const ULevel* InLevel)
	{
		return nullptr;
	}

	/** Whether or not a level entity should add itself to the scene as part of the actor loading on the map
	 *  Default behaviour is never to defer
	 */
	virtual bool ShouldDeferLevelEntitySceneAdd(const UWorld* InWorld, const ULevel* InLevel) const
	{
		return false;
	}
};
