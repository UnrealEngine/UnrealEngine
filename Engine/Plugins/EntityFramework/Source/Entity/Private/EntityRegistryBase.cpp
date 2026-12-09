// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityRegistryBase.h"

#include "Component.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityVerseEngineSubsystem.h"
#include "GameFramework/Actor.h"
#include "SimulationEntity.h"
#include "Utils/ContentScopeRepository.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityRegistryBase)

UEntityRegistryBase* UEntityRegistryBase::GetFromWorld(const UWorld* World)
{
	UEntityRegistryBase* Subsystem = nullptr;
	if (World)
	{
		Subsystem = UWorld::GetSubsystem<UEntityRegistryBase>(World);
	}

	if (!Subsystem && World)
	{
		if (World->PersistentLevel && World->PersistentLevel->OwningWorld)
		{
			Subsystem = UWorld::GetSubsystem<UEntityRegistryBase>(World->PersistentLevel->OwningWorld);
		}
	}
	return Subsystem;
}

bool UEntityRegistryBase::IsValidObject(TNonNullPtr<const UObject> Object)
{
	return !Object->HasAnyFlags(RF_ClassDefaultObject | RF_DefaultSubObject | RF_ArchetypeObject);
}

void UEntityRegistryBase::Register(TNonNullPtr<verse::entity> Entity)
{
	if (UEntityRegistryBase::IsValidObject(Entity) == false)
	{
		return;
	}

	RegisterInternal(Entity);
}

void UEntityRegistryBase::Register(TNonNullPtr<verse::component> Component, TNonNullPtr<verse::entity> Entity)
{
	if (UEntityRegistryBase::IsValidObject(Component) == false || UEntityRegistryBase::IsValidObject(Entity) == false)
	{
		return;
	}

	RegisterInternal(Component, Entity);
}

void UEntityRegistryBase::Unregister(TNonNullPtr<verse::entity> Entity)
{
	if (UEntityRegistryBase::IsValidObject(Entity) == false)
	{
		return;
	}

	UnregisterInternal(Entity);
}

void UEntityRegistryBase::Unregister(TNonNullPtr<verse::component> Component, TNonNullPtr<verse::entity> Entity)
{
	if (UEntityRegistryBase::IsValidObject(Component) == false || UEntityRegistryBase::IsValidObject(Entity) == false)
	{
		return;
	}

	UnregisterInternal(Component, Entity);
}

bool UEntityRegistryBase::SendUp_Impl(TNonNullPtr<verse::entity> Entity, TInterfaceInstance<verse::scene_event> SceneEvent, TFunctionRef<bool(TNonNullPtr<verse::entity>)> CheckEntity, TFunctionRef<bool(TNonNullPtr<verse::component>)> CheckComponent, const bool bOriginIsExternalSim)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SendUp_Setup)

	if (!Entity->IsInScene())
	{
		return false;
	}

	// Set up the requirements for calling into Verse
	const verse::entity* EntityOwner = ASimulationEntity::GetEntityOwner(Entity);
	const UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), EntityOwner);
	const verse::FExecutionContext& ActiveContext = verse::FExecutionContext::GetActiveContext();
	const verse::entity* CurrentSimulationEntity = ASimulationEntity::GetSimulationEntity(Entity);

	TArray<TNonNullPtr<verse::component>> ComponentCache;
	verse::entity* CurrentEntity = Entity;

	while (CurrentEntity)
	{
		verse::entity* NextEntity = CurrentEntity->GetParentNative();
		bool bConsumed = false;

		// Case: Entity is not in a scene hierarchy, so stop here.
		if (!CurrentEntity->IsInScene())
		{
			return false;
		}

		// Case: Entering a new simulation, need to re-issue. Sim entity will decide what happens down that traversal route.
		if (CurrentEntity->IsA<verse::simulation_entity>() && (CurrentEntity != CurrentSimulationEntity))
		{
			return CurrentEntity->SendUpNative(SceneEvent, true);
		}

		// Case: Traversing within the same simulation
		TRACE_CPUPROFILER_EVENT_SCOPE(SendUp_EntityCheck);
		if (Invoke(CheckEntity, CurrentEntity))
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SendUp_ComponentFetch);
			ComponentCache.Reset();
			CurrentEntity->GetComponents(ComponentCache);
			for (TNonNullPtr<verse::component>& CurrentComponent : ComponentCache)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SendUp_ComponentCheck);
				if (CurrentComponent->IsInScene() && Invoke(CheckComponent, CurrentComponent)
					&& verse::component::IsOnReceiveClientRunnable(CurrentComponent->GetClass()))
				{
					TRACE_CPUPROFILER_EVENT_SCOPE(SendUp_ComponentOnReceive);
					AutoRTFM::Transact([&]
					{
						bConsumed |= CurrentComponent->OnReceive(ActiveContext, SceneEvent).Get(false);
					});
				}
			}
		}

		CurrentEntity = NextEntity;

		if (bConsumed)
		{
			return true;
		}
	}

	return false;
}

bool UEntityRegistryBase::SendDown_Impl(TNonNullPtr<verse::entity> Entity, TInterfaceInstance<verse::scene_event> SceneEvent, TFunctionRef<bool(TNonNullPtr<verse::entity>)> CheckEntity, TFunctionRef<bool(TNonNullPtr<verse::component>)> CheckComponent, const bool bOriginIsExternalSim)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SendDown_Setup)

	if (!Entity->IsInScene())
	{
		return false;
	}

	// Set up the requirements for calling into Verse
	const verse::entity* EntityOwner = ASimulationEntity::GetEntityOwner(Entity);
	const UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), EntityOwner);
	const verse::FExecutionContext& ActiveContext = verse::FExecutionContext::GetActiveContext();

	const bool bSkipUserOnReceive = verse::component::ShouldSkipUserOnReceive();

	TArray<TNonNullPtr<verse::entity>> EntityChildrenCache;
	TArray<TNonNullPtr<verse::component>> ComponentCache;

	TArray<verse::entity*> Frontier;
	Frontier.Push(Entity);

	bool bConsumed = false;

	while (!Frontier.IsEmpty() && !bConsumed)
	{
		verse::entity* CurrentEntity = Frontier.Pop(EAllowShrinking::No);

		if (!CurrentEntity->IsInScene())
		{
			continue;
		}

		// Case: Entering a new simulation, need to re-issue. Sim entity will decide what happens down that traversal route.
		if (CurrentEntity->IsA<verse::simulation_entity>() && (CurrentEntity != Entity))
		{
			bConsumed = CurrentEntity->SendDownNative(SceneEvent, true);
		}
		else // Case: Traversing within the same simulation
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SendDown_GetChildrenOfCurrentEntity);
			EntityChildrenCache.Reset();
			CurrentEntity->GetEntities(EntityChildrenCache);

			TRACE_CPUPROFILER_EVENT_SCOPE(SendDown_EntityCheck);
			if (Invoke(CheckEntity, CurrentEntity))
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SendDown_ComponentFetch);
				ComponentCache.Reset();
				CurrentEntity->GetComponents(ComponentCache);
				for (TNonNullPtr<verse::component>& CurrentComponent : ComponentCache)
				{
					TRACE_CPUPROFILER_EVENT_SCOPE(SendDown_ComponentCheck);
					if (CurrentComponent->IsInScene() && Invoke(CheckComponent, CurrentComponent)
						&& verse::component::IsOnReceiveClientRunnable(CurrentComponent->GetClass()))
					{
						TRACE_CPUPROFILER_EVENT_SCOPE(SendDown_ComponentOnReceive);
						AutoRTFM::Transact([&]
						{
							bConsumed |= CurrentComponent->OnReceive(ActiveContext, SceneEvent).Get(false);
						});
					}
				}
			}

			// Push entities onto frontier in reverse order so we visit them in index order when we Pop.
			TRACE_CPUPROFILER_EVENT_SCOPE(SendDown_PushChildren);
			Frontier.Reserve(Frontier.Num() + EntityChildrenCache.Num());
			for (int Idx = EntityChildrenCache.Num() - 1; Idx >= 0; --Idx)
			{
				TNonNullPtr<verse::entity> ChildEntity = EntityChildrenCache[Idx];
				Frontier.Push(ChildEntity);
			}
		}
	}

	return bConsumed;
}
