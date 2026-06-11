// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "SimulationLifetimeComponent.generated.h"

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
};
