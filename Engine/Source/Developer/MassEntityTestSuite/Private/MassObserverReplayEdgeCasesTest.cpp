// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ObserverManager.h"
#include "Mass/ObserverNotificationTypes.h"
#include "MassEntityTestTypes.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::ObserverReplayEdgeCases
{
using UE::Mass::Testing::FScopedDeliverRemovalsUnderLock;

struct FReplayEdgeCaseTestBase : FEntityTestBase
{
	int32 ObservedCount = 0;

	void AddCountingObserver(const EMassObservedOperationFlags Operation)
	{
		UMassTestProcessorBase* Observer = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
		Observer->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		Observer->ForEachEntityChunkExecutionFunction = [CountPtr = &ObservedCount](FMassExecutionContext& Context)
			{
				*CountPtr += Context.GetNumEntities();
			};
		EntityManager->GetObserverManager().AddObserverInstance(FTestFragment_Float::StaticStruct(), Operation, Observer);
	}
};

struct FSingleCreateDestroyedUnderLock : FReplayEdgeCaseTestBase
{
	virtual bool InstantTest() override
	{
		AddCountingObserver(EMassObservedOperationFlags::CreateEntity);
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
			EntityManager->DestroyEntity(Entity);
		}
		AITEST_EQUAL("An entity created and destroyed under one lock is never announced", ObservedCount, 0);

		// control in its own lock: a second create in the scope above would turn the single-handle entry into a collection
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->CreateEntity(FloatsArchetype);
		}
		AITEST_EQUAL("An entity created under a lock and kept is announced once", ObservedCount, 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSingleCreateDestroyedUnderLock, "System.Mass.Observer.Replay.SingleCreateDestroyedUnderLock");

struct FSingleAddDestroyedUnderBufferedLock : FReplayEdgeCaseTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);
		const FMassEntityHandle Survivor = EntityManager->CreateEntity(IntsArchetype);
		AddCountingObserver(EMassObservedOperationFlags::AddElement);
		{
			const FScopedDeliverRemovalsUnderLock BufferedRegime(false);
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());
			EntityManager->DestroyEntity(Entity);
		}
		AITEST_EQUAL("A buffered single-entity Add whose entity is gone by the release reaches no observer", ObservedCount, 0);

		// control in its own lock: a second Add in the scope above would coalesce into a collection entry
		{
			const FScopedDeliverRemovalsUnderLock BufferedRegime(false);
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->AddFragmentToEntity(Survivor, FTestFragment_Float::StaticStruct());
		}
		AITEST_EQUAL("A buffered single-entity Add whose entity survives reaches the observer once", ObservedCount, 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSingleAddDestroyedUnderBufferedLock, "System.Mass.Observer.Replay.SingleAddDestroyedUnderBufferedLock");

struct FCreationContextCoversOnlyItsOwnEntities : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		TArray<FMassEntityHandle> ContextEntities;
		TArray<FMassEntityHandle> EntitiesInContext;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			// created under the plain lock, before any creation context exists
			EntityManager->CreateEntity(FloatsArchetype);

			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsArchetype, 2, ContextEntities);
			for (const FMassArchetypeEntityCollection& Collection : CreationContext->GetEntityCollections(*EntityManager.Get()))
			{
				Collection.ExportEntityHandles(EntitiesInContext);
			}
		}
		AITEST_EQUAL("BatchCreateEntities created the requested entities", ContextEntities.Num(), 2);
		AITEST_EQUAL("The creation context's collections list as many entities as it created", EntitiesInContext.Num(), ContextEntities.Num());
		for (const FMassEntityHandle Entity : ContextEntities)
		{
			AITEST_TRUE("Every entity created through the context is in its collections", EntitiesInContext.Contains(Entity));
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCreationContextCoversOnlyItsOwnEntities, "System.Mass.Observer.Replay.CreationContextCoversOnlyItsOwnEntities");

} // namespace UE::Mass::Test::ObserverReplayEdgeCases

UE_ENABLE_OPTIMIZATION_SHIP
