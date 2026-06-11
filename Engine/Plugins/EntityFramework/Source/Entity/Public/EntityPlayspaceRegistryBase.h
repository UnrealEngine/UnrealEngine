// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"

#include "EntityPlayspaceRegistryBase.generated.h"

#define UE_API ENTITY_API

class ASimulationEntity;
class UObject;

namespace verse { class simulation_entity; }

UCLASS(MinimalAPI, Abstract)
class UEntityPlayspaceRegistryBase : public UWorldSubsystem
{
	GENERATED_BODY()

private:
	friend ASimulationEntity;

	static UE_API UEntityPlayspaceRegistryBase* GetFromWorld(const UWorld* World);
	static UE_API bool IsValidObject(TNotNull<const UObject*> Object);

	static UE_API void SetupSimulationEntity(TNotNull<ASimulationEntity*> SimulationEntityWrapper, TNotNull<verse::simulation_entity*> SimulationEntity);

	// Should be overridden
	virtual void SetupSimulationEntityInternal(TNotNull<ASimulationEntity*> SimulationEntityWrapper, TNotNull<verse::simulation_entity*> SimulationEntity) const PURE_VIRTUAL(UEntityRegistryBase::SetupSimulationEntityInternal, );
};

#undef UE_API
