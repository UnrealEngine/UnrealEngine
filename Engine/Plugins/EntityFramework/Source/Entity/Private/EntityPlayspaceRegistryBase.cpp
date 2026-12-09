// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPlayspaceRegistryBase.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "SimulationEntity.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPlayspaceRegistryBase)

UEntityPlayspaceRegistryBase* UEntityPlayspaceRegistryBase::GetFromWorld(const UWorld* World)
{
	UEntityPlayspaceRegistryBase* Subsystem = nullptr;
	if (World)
	{
		Subsystem = UWorld::GetSubsystem<UEntityPlayspaceRegistryBase>(World);
	}

	if (!Subsystem && World)
	{
		if (World->PersistentLevel && World->PersistentLevel->OwningWorld)
		{
			Subsystem = UWorld::GetSubsystem<UEntityPlayspaceRegistryBase>(World->PersistentLevel->OwningWorld);
		}
	}
	return Subsystem;
}

bool UEntityPlayspaceRegistryBase::IsValidObject(TNotNull<const UObject*> Object)
{
	return !Object->HasAnyFlags(RF_ClassDefaultObject | RF_DefaultSubObject | RF_ArchetypeObject);
}

void UEntityPlayspaceRegistryBase::SetupSimulationEntity(TNotNull<ASimulationEntity*> SimulationEntityWrapper, TNotNull<verse::simulation_entity*> SimulationEntity)
{
	if (UEntityPlayspaceRegistryBase::IsValidObject(SimulationEntityWrapper) == false)
	{
		return;
	}

	if (UEntityPlayspaceRegistryBase::IsValidObject(SimulationEntity) == false)
	{
		return;
	}

	if (UEntityPlayspaceRegistryBase* Impl = UEntityPlayspaceRegistryBase::GetFromWorld(SimulationEntityWrapper->GetWorld()))
	{
		Impl->SetupSimulationEntityInternal(SimulationEntityWrapper, SimulationEntity);
	}
}