// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LevelEntityReregisterSubsystem.h"

#include "ComponentReregisterContext.h"
#include "EngineUtils.h"
#include "Entity.h"
#include "LevelEntity.h"
#include "SimulationEntity.h"

void ULevelEntityReregisterSubsystem::PostInitialize()
{
	Super::PostInitialize();

	FGlobalComponentReregisterContext::OnGlobalComponentReregisterContextCreated().AddUObject(this, &ULevelEntityReregisterSubsystem::OnGlobalComponentReregisterContextCreated);
	FGlobalComponentReregisterContext::OnGlobalComponentReregisterContextDestroyed().AddUObject(this, &ULevelEntityReregisterSubsystem::OnGlobalComponentReregisterContextDestroyed);
}

void ULevelEntityReregisterSubsystem::Deinitialize()
{
	FGlobalComponentReregisterContext::OnGlobalComponentReregisterContextCreated().RemoveAll(this);
	FGlobalComponentReregisterContext::OnGlobalComponentReregisterContextDestroyed().RemoveAll(this);

	Super::Deinitialize();
}

void ULevelEntityReregisterSubsystem::OnGlobalComponentReregisterContextCreated()
{
	// Mirrors the tear-down half of ALevelEntity::UnregisterAllComponents(), which a global
	// reregister sweep never calls (see class comment).
	check(ReregisteringLevelEntities.IsEmpty());
	for (TActorIterator<ALevelEntity> It(GetWorld()); It; ++It)
	{
		ALevelEntity* LevelEntity = *It;
		// bEntitiesAddedToScene gates the snapshot as well as the removal: RemoveEntitiesFromScene() is a
		// no-op without it, so snapshotting regardless would have the Destroyed handler add an entity the
		// sweep never took out.
		if (!LevelEntity->bSuspendWorldNotification && LevelEntity->bEntitiesAddedToScene)
		{
			LevelEntity->RemoveEntitiesFromScene();
			ReregisteringLevelEntities.Add(LevelEntity);
		}
	}

	// level_entity children are handled by the loop above; simulation_entity children (e.g. a game's own
	// round/lifetime sim entities) already self-heal across the sweep elsewhere, so both are excluded from this pass.
	check(ReregisteringTransientEntities.IsEmpty());
	if (verse::simulation_entity* RootSimEntity = ASimulationEntity::GetRootSimulationEntity(GetWorld()))
	{
		TArray<TNotNull<verse::entity*>> TransientEntities;
		TArray<TNonNullPtr<verse::entity>> Children;
		RootSimEntity->GetEntities(Children);
		for (TNonNullPtr<verse::entity> Child : Children)
		{
			verse::entity* ChildEntity = Child.Get();
			if (!ChildEntity->IsA<verse::level_entity>() && !ChildEntity->IsA<verse::simulation_entity>())
			{
				TransientEntities.Add(ChildEntity);
				ReregisteringTransientEntities.Add(ChildEntity);
			}
		}

		if (!TransientEntities.IsEmpty())
		{
			RootSimEntity->RemoveEntitiesNative(TransientEntities);
		}
	}
}

void ULevelEntityReregisterSubsystem::OnGlobalComponentReregisterContextDestroyed()
{
	// Mirrors the rebuild half of ALevelEntity::PreRegisterAllComponents(), over exactly the set the
	// Created handler removed - an entity this subsystem took out of the scene has to go back in,
	// including one whose owning actor is still mid-registration.
	for (const TWeakObjectPtr<ALevelEntity>& WeakLevelEntity : ReregisteringLevelEntities)
	{
		ALevelEntity* LevelEntity = WeakLevelEntity.Get();
		if (!LevelEntity)
		{
			continue;
		}

		UWorld* World = LevelEntity->GetWorld();
		if (!LevelEntity->bSuspendWorldNotification && World && LevelEntity->IsValidWorldForSimulation(World))
		{
			LevelEntity->AddEntitiesToScene();
		}
	}
	ReregisteringLevelEntities.Empty();

	TArray<TNotNull<verse::entity*>> TransientEntitiesToReadd;
	for (const TWeakObjectPtr<verse::entity>& WeakEntity : ReregisteringTransientEntities)
	{
		if (verse::entity* Entity = WeakEntity.Get())
		{
			TransientEntitiesToReadd.Add(Entity);
		}
	}
	ReregisteringTransientEntities.Empty();

	if (!TransientEntitiesToReadd.IsEmpty())
	{
		if (verse::simulation_entity* RootSimEntity = ASimulationEntity::GetRootSimulationEntity(GetWorld()))
		{
			RootSimEntity->AddEntitiesNative(TransientEntitiesToReadd);
		}
	}
}
