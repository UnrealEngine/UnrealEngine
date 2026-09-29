// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mesh/MassRenderStateTeardown.h"

#include "ComponentRecreateRenderStateContext.h"
#include "ComponentReregisterContext.h"
#include "Engine/World.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
#include "Mass/EntityUtils.h"
#include "Light/MassEngineLightFragments.h"
#include "Light/MassLightRenderStateFragment.h"
#include "Mass/CommandBuffer.h"
#include "Mass/ExecutionContext.h"
#include "MassDestroyRenderStateContext.h"
#include "MassEngineSceneUtils.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassRenderStateHelper.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassRenderStateTeardown)

namespace UE::MassEngine::Mesh
{
	void DestroyAllRenderStateEntities(FMassEntityManager& EntityManager)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MassEngine::DestroyAllRenderStateEntities);

		auto DestroyMatchingEntities = [&EntityManager](TFunctionRef<void(FMassEntityQuery&)> ConfigureQuery)
		{
			FMassEntityQuery Query(EntityManager.AsShared());
			ConfigureQuery(Query);

			TArray<FMassEntityHandle> Entities;
			FMassExecutionContext Context(EntityManager);
			Query.ForEachEntityChunk(Context, [&Entities](FMassExecutionContext& ChunkContext)
			{
				Entities.Append(ChunkContext.GetEntities());
			});

			if (Entities.Num() > 0)
			{
				TArray<FMassArchetypeEntityCollection> Collections;
				UE::Mass::Utils::CreateEntityCollections(EntityManager, Entities, FMassArchetypeEntityCollection::NoDuplicates, Collections);
				EntityManager.BatchDestroyEntityChunks(Collections);
			}
		};

		// Run the destruction gameplay teardown already deferred, so their observers release proxies while the entities they reference are still alive.
		EntityManager.FlushCommands();

		// ISM instance entities first: their destroy observer dereferences the linked group entity, so the groups must still be alive when it runs.
		// The flush in between drains the commands that observer defers (e.g. the proxy-recreation tag removal on the linked group).
		DestroyMatchingEntities([](FMassEntityQuery& Query)
		{
			Query.AddRequirement<FMassRenderISMInstanceFragment>(EMassFragmentAccess::ReadOnly);
		});
		EntityManager.FlushCommands();

		// Then everything still holding render state: the ISM group entities, any non-gameplay-owned primitive entity, and the lights.
		DestroyMatchingEntities([](FMassEntityQuery& Query)
		{
			Query.AddRequirement<FMassRenderStateFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Any);
			Query.AddRequirement<FMassLightRenderStateFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Any);
		});
		EntityManager.FlushCommands();
	}

	// Gathers every entity carrying the fragment before any mutation.
	// Marking dirty can move an entity between archetypes underneath a live chunk iterator.
	template <typename TRenderStateFragment>
	TArray<FMassEntityHandle> GatherRenderStateEntities(FMassEntityManager& EntityManager)
	{
		FMassEntityQuery Query(EntityManager.AsShared());
		Query.AddRequirement<TRenderStateFragment>(EMassFragmentAccess::ReadOnly);

		TArray<FMassEntityHandle> Entities;
		FMassExecutionContext Context(EntityManager);
		Query.ForEachEntityChunk(Context, [&Entities](FMassExecutionContext& ChunkContext)
		{
			Entities.Append(ChunkContext.GetEntities());
		});
		return Entities;
	}

	void MarkAllPrimitiveRenderStateDirty(FMassEntityManager& EntityManager)
	{
		for (const FMassEntityHandle& Entity : GatherRenderStateEntities<FMassRenderStateFragment>(EntityManager))
		{
			// Destroys the proxy synchronously: this sweep also runs off a material shader-map recompile,
			// so a stale proxy must not survive to dispatch against the released uniform buffer.
			EntityManager.GetFragmentDataChecked<FMassRenderStateFragment>(Entity).GetRenderStateHelper().MarkRenderStateDirty();
		}
	}

	// Lights destroy into one batch and drop their created tag for the whole set.
	void MarkAllLightRenderStateDirty(FMassEntityManager& EntityManager)
	{
		const TArray<FMassEntityHandle> Entities = GatherRenderStateEntities<FMassLightRenderStateFragment>(EntityManager);
		if (Entities.IsEmpty())
		{
			return;
		}

		// A world without a scene never created a proxy, so only the tags need clearing.
		if (FSceneInterface* Scene = UE::MassEngine::GetScene(EntityManager))
		{
			// Flushed as the scope ends, which keeps the synchronous-destroy guarantee of the primitive sweep.
			FMassDestroyRenderStateContext BatchingContext(Scene);
			for (const FMassEntityHandle& Entity : Entities)
			{
				EntityManager.GetFragmentDataChecked<FMassLightRenderStateFragment>(Entity).ReleaseSceneProxy(BatchingContext);
			}
		}

		// Reachable from engine delegates inside a processing window, where only a deferred command may change a composition.
		if (EntityManager.IsProcessing())
		{
			EntityManager.Defer().RemoveTag<FMassLightSceneProxyCreatedTag>(Entities);
		}
		else
		{
			FMassTagBitSet CreatedTag;
			CreatedTag.Add<FMassLightSceneProxyCreatedTag>();
			TArray<FMassArchetypeEntityCollection> Collections;
			UE::Mass::Utils::CreateEntityCollections(EntityManager, Entities, FMassArchetypeEntityCollection::NoDuplicates, Collections);
			EntityManager.BatchChangeTagsForEntities(Collections, FMassTagBitSet(), CreatedTag);
		}
	}

	void RefreshAllRenderStateEntities(FMassEntityManager& EntityManager)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MassEngine::RefreshAllRenderStateEntities);

		MarkAllPrimitiveRenderStateDirty(EntityManager);
		// Light proxies capture their light function material at construction, so the same recompile invalidates them.
		MarkAllLightRenderStateDirty(EntityManager);
	}
}

bool UMassRenderStateTeardownSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}

	const UWorld* World = Cast<UWorld>(Outer);
	if (!World)
	{
		return false;
	}

	// Only the world types that run Mass render state processors need the sweep.
	// Preview, RPC and inactive worlds would just register a delegate that never has anything to do.
	switch (World->WorldType)
	{
	case EWorldType::Game:
	case EWorldType::PIE:
	case EWorldType::Editor:
		return true;

	default:
		return false;
	}
}

void UMassRenderStateTeardownSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	PostWorldCleanupHandle = FWorldDelegates::OnPostWorldCleanup.AddUObject(this, &UMassRenderStateTeardownSubsystem::OnPostWorldCleanup);
	GlobalReregisterDestroyedHandle = FGlobalComponentReregisterContext::OnGlobalComponentReregisterContextDestroyed().AddUObject(this
		, &UMassRenderStateTeardownSubsystem::OnGlobalRenderStateInvalidationEnded);
	GlobalRecreateRenderStateDestroyedHandle = FGlobalComponentRecreateRenderStateContext::OnGlobalComponentRecreateRenderStateContextDestroyed().AddUObject(this
		, &UMassRenderStateTeardownSubsystem::OnGlobalRenderStateInvalidationEnded);
}

void UMassRenderStateTeardownSubsystem::PreDeinitialize()
{
	FGlobalComponentReregisterContext::OnGlobalComponentReregisterContextDestroyed().Remove(GlobalReregisterDestroyedHandle);
	FGlobalComponentRecreateRenderStateContext::OnGlobalComponentRecreateRenderStateContextDestroyed().Remove(GlobalRecreateRenderStateDestroyedHandle);
	GlobalReregisterDestroyedHandle.Reset();
	GlobalRecreateRenderStateDestroyedHandle.Reset();

	Super::PreDeinitialize();
}

void UMassRenderStateTeardownSubsystem::Deinitialize()
{
	FWorldDelegates::OnPostWorldCleanup.Remove(PostWorldCleanupHandle);
	FGlobalComponentReregisterContext::OnGlobalComponentReregisterContextDestroyed().Remove(GlobalReregisterDestroyedHandle);
	FGlobalComponentRecreateRenderStateContext::OnGlobalComponentRecreateRenderStateContextDestroyed().Remove(GlobalRecreateRenderStateDestroyedHandle);

	Super::Deinitialize();
}

void UMassRenderStateTeardownSubsystem::OnPostWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
{
	// Only sweep the full-cleanup path: that is the one that deinitializes the entity manager (discarding pending commands) and releases the FScene.
	if (World != GetWorld() || !bCleanupResources)
	{
		return;
	}

	// A world built with InitializeScenes(false) never had an FScene, so no proxy was ever created and there is nothing to release.
	// Deliberately silent rather than an ensure: the sweep only exists to get proxies out before the scene is deleted.
	if (World->Scene == nullptr)
	{
		return;
	}

	if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(World))
	{
		UE::MassEngine::Mesh::DestroyAllRenderStateEntities(EntitySubsystem->GetMutableEntityManager());
	}
}

void UMassRenderStateTeardownSubsystem::OnGlobalRenderStateInvalidationEnded()
{
	// Both source delegates are process-wide statics, so every world's subsystem instance gets this callback.
	// It fires regardless of which world's components the sweep that triggered it actually concerned.
	UWorld* World = GetWorld();
	if (!World || World->Scene == nullptr)
	{
		return;
	}

	if (UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(World))
	{
		UE::MassEngine::Mesh::RefreshAllRenderStateEntities(EntitySubsystem->GetMutableEntityManager());
	}
}
