// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Entity.h"
#include "GameFramework/Actor.h"
#include "SimulationEntity.h"
#include "UObject/Object.h"

class UWorld;

namespace UE::EntityEQS::Private
{
	/**
	 * Simulation entity whose entities a generator searches: the one that owns an entity querier, or the most
	 * relevant one of an actor querier (its playspace sub-simulation, when it has one). Falls back to the root
	 * simulation entity of World. Lookup only: never creates an entity or a component.
	 */
	inline verse::simulation_entity* FindQuerySimulationEntity(const UObject& QueryOwner, const UWorld& World)
	{
		if (verse::entity* OwnerEntity = Cast<verse::entity>(const_cast<UObject*>(&QueryOwner)))
		{
			if (verse::simulation_entity* Simulation = ASimulationEntity::GetSimulationEntity(OwnerEntity))
			{
				return Simulation;
			}
		}
		else if (const AActor* OwnerActor = Cast<AActor>(&QueryOwner))
		{
			if (verse::simulation_entity* Simulation = ASimulationEntity::GetSimulationEntity(&World, OwnerActor))
			{
				return Simulation;
			}
		}

		return ASimulationEntity::GetRootSimulationEntity(&World);
	}
}
