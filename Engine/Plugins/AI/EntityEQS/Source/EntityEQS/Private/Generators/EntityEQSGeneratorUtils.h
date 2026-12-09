// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Entity.h"
#include "GameFramework/Actor.h"
#include "SimulationEntity.h"
#include "UObject/Object.h"

class UWorld;

namespace UE::EntityEQS::Private
{
	/**
	 * Simulation entity whose entities a generator searches: the one that owns an entity querier (null when the
	 * entity is in no simulation, so a detached querier does not search the world), or the most relevant one of an
	 * actor querier (its playspace sub-simulation, when it has one). Other owners and actors without a simulation
	 * fall back to the root simulation entity of World. Lookup only: never creates an entity or a component.
	 */
	inline verse::simulation_entity* FindQuerySimulationEntity(const UObject& QueryOwner, const UWorld& World)
	{
		if (verse::entity* OwnerEntity = Cast<verse::entity>(const_cast<UObject*>(&QueryOwner)))
		{
			return ASimulationEntity::GetSimulationEntity(OwnerEntity);
		}

		if (const AActor* OwnerActor = Cast<AActor>(&QueryOwner))
		{
			if (verse::simulation_entity* Simulation = ASimulationEntity::GetSimulationEntity(&World, OwnerActor))
			{
				return Simulation;
			}
		}

		return ASimulationEntity::GetRootSimulationEntity(&World);
	}
}
