// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ObserverManager.h"
#include "Mass/ObserverNotificationTypes.h"
#include "Mass/TestableEnsures.h"
#include "MassEntityTestTypes.h"
#include "Misc/ScopeExit.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::ObserverLockDelivery
{
using UE::Mass::Testing::FScopedDeliverRemovalsUnderLock;
using FDiagnosticCounter = UE::Mass::Testing::FObserverLockDiagnosticCounter;


struct FObservation
{
	EMassObservedOperationFlags Operation;
	FMassEntityHandle Entity;
	float Value;
};

struct FDeliveryTestBase : FEntityTestBase
{
	UMassTestProcessorBase* AddObserver = nullptr;
	UMassTestProcessorBase* RemoveObserver = nullptr;
	TArray<FObservation> Observations;

	virtual bool SetUp() override
	{
		if (FEntityTestBase::SetUp() == false)
		{
			return false;
		}

		AddObserver = MakeObserver(EMassObservedOperationFlags::Add);
		RemoveObserver = MakeObserver(EMassObservedOperationFlags::Remove);
		return true;
	}

	UMassTestProcessorBase* MakeObserver(const EMassObservedOperationFlags Operation)
	{
		UMassTestProcessorBase* Observer = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
		Observer->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		Observer->ForEachEntityChunkExecutionFunction = [ObservationsPtr = &Observations, Operation](FMassExecutionContext& Context)
			{
				const TConstArrayView<FTestFragment_Float> Floats = Context.GetFragmentView<FTestFragment_Float>();
				for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
				{
					ObservationsPtr->Add({Operation, Context.GetEntity(EntityIt), Floats[EntityIt].Value});
				}
			};
		EntityManager->GetObserverManager().AddObserverInstance(FTestFragment_Float::StaticStruct(), Operation, Observer);
		return Observer;
	}

	int32 CountObservations(const EMassObservedOperationFlags Operation, const FMassEntityHandle Entity) const
	{
		int32 Count = 0;
		for (const FObservation& Observation : Observations)
		{
			Count += (Observation.Operation == Operation && Observation.Entity == Entity) ? 1 : 0;
		}
		return Count;
	}

	FMassEntityHandle CreateFloatEntity(const float Value)
	{
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
		EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entity).Value = Value;
		// the creation itself notified the Add observer
		// the tests below start from a clean record
		Observations.Reset();
		return Entity;
	}
};

struct FRemoveUnderLockIsDeliveredBeforeTheMove : FDeliveryTestBase
{
	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		const FMassEntityHandle Entity = CreateFloatEntity(5.f);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Float::StaticStruct());

			AITEST_EQUAL("The remove observer runs before RemoveFragmentFromEntity returns", Observations.Num(), 1);
			AITEST_EQUAL("It runs for the entity losing the fragment", Observations[0].Entity, Entity);
			AITEST_EQUAL("It reads the value about to be removed", Observations[0].Value, 5.f);
			AITEST_EQUAL("Nothing is reported as lost", Reported.GetCount(), 0);
		}
		AITEST_EQUAL("Releasing the lock delivers nothing more", Observations.Num(), 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRemoveUnderLockIsDeliveredBeforeTheMove, "System.Mass.Observer.LockDelivery.RemoveUnderLockIsDeliveredBeforeTheMove");

struct FDestroyUnderLockIsDeliveredBeforeTheMove : FDeliveryTestBase
{
	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		const FMassEntityHandle Entity = CreateFloatEntity(6.f);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->DestroyEntity(Entity);

			AITEST_EQUAL("The remove observer runs before DestroyEntity returns", Observations.Num(), 1);
			AITEST_EQUAL("It reads the value about to be destroyed", Observations[0].Value, 6.f);
			AITEST_EQUAL("Nothing is reported as lost", Reported.GetCount(), 0);
		}
		AITEST_FALSE("The entity is gone", EntityManager->IsEntityValid(Entity));
		AITEST_EQUAL("Releasing the lock delivers nothing more", Observations.Num(), 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDestroyUnderLockIsDeliveredBeforeTheMove, "System.Mass.Observer.LockDelivery.DestroyUnderLockIsDeliveredBeforeTheMove");

struct FRemoveUnderCreationContextIsDelivered : FDeliveryTestBase
{
	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		const FMassEntityHandle Entity = CreateFloatEntity(7.f);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		TArray<FMassEntityHandle> CreatedEntities;
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsArchetype, 2, CreatedEntities);
			EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Float::StaticStruct());

			AITEST_EQUAL("The remove observer runs for the pre-existing entity before the call returns", CountObservations(EMassObservedOperationFlags::Remove, Entity), 1);
			AITEST_EQUAL("Nothing is reported as lost", Reported.GetCount(), 0);
		}
		AITEST_EQUAL("Releasing the context delivers the created entities' Add exactly once each"
			, CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]) + CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[1]), 2);
		AITEST_EQUAL("No other notification is delivered", Observations.Num(), 3);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRemoveUnderCreationContextIsDelivered, "System.Mass.Observer.LockDelivery.RemoveUnderCreationContextIsDelivered");

struct FRemoveOnEntityBeingCreatedIsSkipped : FDeliveryTestBase
{
	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		const FMassEntityHandle PreExisting = CreateFloatEntity(9.f);

		TArray<FMassEntityHandle> CreatedEntities;
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsArchetype, 2, CreatedEntities);
			EntityManager->RemoveFragmentFromEntity(CreatedEntities[0], FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("An entity still being created has had no Add yet, so it gets no Remove either", Observations.Num(), 0);

			// the same call on an entity outside the creation collection is delivered: the skip is per entity, not per regime
			EntityManager->RemoveFragmentFromEntity(PreExisting, FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("The pre-existing entity's Remove is delivered", CountObservations(EMassObservedOperationFlags::Remove, PreExisting), 1);
			AITEST_EQUAL("Nothing is reported as lost", Reported.GetCount(), 0);
		}
		AITEST_EQUAL("The Create replay notifies the entity that kept the fragment", CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[1]), 1);
		AITEST_EQUAL("The entity that lost the fragment before its Create is never notified", CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]), 0);
		AITEST_EQUAL("No other notification is delivered", Observations.Num(), 2);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRemoveOnEntityBeingCreatedIsSkipped, "System.Mass.Observer.LockDelivery.RemoveOnEntityBeingCreatedIsSkipped");

struct FBatchRemoveIsNarrowedToEntitiesNotBeingCreated : FDeliveryTestBase
{
	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		// entities keep an Int fragment: a batched composition change may not leave an archetype empty
		const FMassEntityHandle PreExisting = EntityManager->CreateEntity(FloatsIntsArchetype);
		EntityManager->GetFragmentDataChecked<FTestFragment_Float>(PreExisting).Value = 10.f;
		Observations.Reset();

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		TArray<FMassEntityHandle> CreatedEntities;
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsIntsArchetype, 2, CreatedEntities);

			// one batch, same archetype: a created entity and a pre-existing one
			const FMassEntityHandle Batch[] = {CreatedEntities[0], PreExisting};
			EntityManager->BatchRemoveElementFromEntities(Batch, FTestFragment_Float::StaticStruct());

			AITEST_EQUAL("Only the pre-existing entity's Remove is delivered", Observations.Num(), 1);
			AITEST_EQUAL("It is the pre-existing entity", Observations[0].Entity, PreExisting);
			AITEST_EQUAL("With its value", Observations[0].Value, 10.f);
			AITEST_EQUAL("Nothing is reported as lost", Reported.GetCount(), 0);
		}
		AITEST_FALSE("The created entity did lose the fragment", EntityManager->GetArchetypeComposition(EntityManager->GetArchetypeForEntity(CreatedEntities[0])).Contains(FTestFragment_Float::StaticStruct()));
		AITEST_EQUAL("The Create replay notifies the entity that kept the fragment", CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[1]), 1);
		AITEST_EQUAL("No other notification is delivered", Observations.Num(), 2);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBatchRemoveIsNarrowedToEntitiesNotBeingCreated, "System.Mass.Observer.LockDelivery.BatchRemoveIsNarrowedToEntitiesNotBeingCreated");

struct FBatchAddUnderCreationContextReplaysOnlyOutsideEntities : FDeliveryTestBase
{
	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		const FMassEntityHandle PreExisting = EntityManager->CreateEntity(IntsArchetype);
		Observations.Reset();

		TArray<FMassEntityHandle> CreatedEntities;
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(IntsArchetype, 2, CreatedEntities);

			// one batch, same archetype: the buffered Add covers both entities, the Create replay covers the first
			const FMassEntityHandle Batch[] = {CreatedEntities[0], PreExisting};
			EntityManager->BatchAddElementToEntities(Batch, FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("Nothing is delivered while the context is alive", Observations.Num(), 0);
		}
		AITEST_EQUAL("The created entity is notified once, through its Create replay", CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]), 1);
		AITEST_EQUAL("The pre-existing entity is notified once, through the buffered Add", CountObservations(EMassObservedOperationFlags::Add, PreExisting), 1);
		AITEST_EQUAL("The created entity without the fragment is not notified", CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[1]), 0);
		AITEST_EQUAL("No other notification is delivered", Observations.Num(), 2);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBatchAddUnderCreationContextReplaysOnlyOutsideEntities, "System.Mass.Observer.LockDelivery.BatchAddUnderCreationContextReplaysOnlyOutsideEntities");

struct FAddThenRemoveUnderLockKeepsOrder : FDeliveryTestBase
{
	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);
		Observations.Reset();

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("The Add is buffered by the lock", Observations.Num(), 0);
			EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entity).Value = 8.f;

			EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Float::StaticStruct());

			AITEST_EQUAL("Add then Remove are both delivered before the removal returns", Observations.Num(), 2);
			AITEST_EQUAL("Add comes first", Observations[0].Operation, EMassObservedOperationFlags::Add);
			AITEST_EQUAL("The drained Add sees the value set after the Add", Observations[0].Value, 8.f);
			AITEST_EQUAL("Remove comes second", Observations[1].Operation, EMassObservedOperationFlags::Remove);
			AITEST_EQUAL("The Remove sees the value about to be removed", Observations[1].Value, 8.f);
			AITEST_EQUAL("Nothing is reported as lost", Reported.GetCount(), 0);
		}
		AITEST_EQUAL("Releasing the lock does not replay the drained Add", Observations.Num(), 2);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAddThenRemoveUnderLockKeepsOrder, "System.Mass.Observer.LockDelivery.AddThenRemoveUnderLockKeepsOrder");


struct FAddOnOtherEntityUnderCreationContextIsDeliveredOnce : FDeliveryTestBase
{
	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);
		Observations.Reset();

		TArray<FMassEntityHandle> CreatedEntities;
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsArchetype, 3, CreatedEntities);
			EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("Nothing is delivered while the context is alive", Observations.Num(), 0);
		}
		AITEST_EQUAL("The pre-existing entity's Add is delivered once", CountObservations(EMassObservedOperationFlags::Add, Entity), 1);
		for (const FMassEntityHandle Created : CreatedEntities)
		{
			AITEST_EQUAL("Each created entity is notified once", CountObservations(EMassObservedOperationFlags::Add, Created), 1);
		}
		AITEST_EQUAL("No other notification is delivered", Observations.Num(), 4);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAddOnOtherEntityUnderCreationContextIsDeliveredOnce, "System.Mass.Observer.LockDelivery.AddOnOtherEntityUnderCreationContextIsDeliveredOnce");

struct FAddOnCreatedEntityAfterContextReleaseIsNotDuplicated : FDeliveryTestBase
{
	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;

		TArray<FMassEntityHandle> CreatedEntities;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			{
				TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(IntsArchetype, 2, CreatedEntities);
			}
			// context released, lock still alive: the Add is buffered while the Create replay is still pending for the same entity
			EntityManager->AddFragmentToEntity(CreatedEntities[0], FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("Nothing is delivered while the lock is alive", Observations.Num(), 0);
		}
		AITEST_EQUAL("The created entity is notified once, through its Create replay", CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]), 1);
		AITEST_EQUAL("The entity without the fragment is not notified", CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[1]), 0);
		AITEST_EQUAL("No other notification is delivered", Observations.Num(), 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAddOnCreatedEntityAfterContextReleaseIsNotDuplicated, "System.Mass.Observer.LockDelivery.AddOnCreatedEntityAfterContextReleaseIsNotDuplicated");

/** The batch destroy routes deliver under a lock too: the checkf that used to refuse them is relaxed to the regime the delivery covers. */
struct FBatchDestroyUnderLockIsDeliveredBeforeTheMove : FDeliveryTestBase
{
	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		const FMassEntityHandle Entity = CreateFloatEntity(6.f);

		FInProgressTestScope TestScope;
		FDiagnosticCounter Reported;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->BatchDestroyEntities({Entity});

			AITEST_EQUAL("The remove observer runs before BatchDestroyEntities returns", Observations.Num(), 1);
			AITEST_EQUAL("It reads the value about to be destroyed", Observations[0].Value, 6.f);
			AITEST_EQUAL("Nothing is reported as lost", Reported.GetCount(), 0);
		}
		AITEST_FALSE("The entity is gone", EntityManager->IsEntityValid(Entity));
		AITEST_EQUAL("Releasing the lock delivers nothing more", Observations.Num(), 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBatchDestroyUnderLockIsDeliveredBeforeTheMove, "System.Mass.Observer.LockDelivery.BatchDestroyUnderLockIsDeliveredBeforeTheMove");

/**
 * With mass.commands.LockObserversDuringFlushing the flush keeps its lock through the Remove group when the lock delivers removals,
 * so a deferred removal reaches the remove observer before the data goes and the flush's Adds stay batched.
 */
struct FFlushKeepsTheLockThroughRemovals : FDeliveryTestBase
{
	// the observer lambda outlives InstantTest, so what it records lives on the fixture
	bool bRemoveObservedUnderLock = false;

	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		IConsoleVariable* LockDuringFlushing = IConsoleManager::Get().FindConsoleVariable(TEXT("mass.commands.LockObserversDuringFlushing"));
		AITEST_NOT_NULL("The flush lock console variable exists", LockDuringFlushing);
		const bool bPreviousLockDuringFlushing = LockDuringFlushing->GetBool();
		LockDuringFlushing->Set(true, ECVF_SetByCode);
		ON_SCOPE_EXIT
		{
			LockDuringFlushing->Set(bPreviousLockDuringFlushing, ECVF_SetByCode);
		};

		const FMassEntityHandle Entity = CreateFloatEntity(7.f);
		RemoveObserver->ForEachEntityChunkExecutionFunction = [this](FMassExecutionContext& Context)
			{
				bRemoveObservedUnderLock = Context.GetEntityManagerChecked().GetObserverManager().IsLocked();
				const TConstArrayView<FTestFragment_Float> Floats = Context.GetFragmentView<FTestFragment_Float>();
				for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
				{
					Observations.Add({EMassObservedOperationFlags::Remove, Context.GetEntity(EntityIt), Floats[EntityIt].Value});
				}
			};

		// the Add command puts the flush in the locked groups; the removal lands in the group that used to release the lock
		EntityManager->Defer().AddFragment<FTestFragment_Int>(Entity);
		EntityManager->Defer().RemoveFragment<FTestFragment_Float>(Entity);
		EntityManager->FlushCommands();

		AITEST_EQUAL("The remove observer ran once", CountObservations(EMassObservedOperationFlags::Remove, Entity), 1);
		AITEST_TRUE("It ran while the flush still held its lock", bRemoveObservedUnderLock);
		AITEST_EQUAL("It read the value about to be removed", Observations.Last().Value, 7.f);
		AITEST_FALSE("The fragment is gone", EntityManager->GetFragmentDataPtr<FTestFragment_Float>(Entity) != nullptr);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FFlushKeepsTheLockThroughRemovals, "System.Mass.Observer.LockDelivery.FlushKeepsTheLockThroughRemovals");

/** An observer registered for AddElement alone is not part of a Create replay, so the created entity's buffered Add still reaches it. */
struct FAddElementOnlyObserverHearsACreatedEntitysAdd : FDeliveryTestBase
{
	// the observer lambda outlives InstantTest, so what it records lives on the fixture
	TArray<FMassEntityHandle> AddElementObservations;

	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		UMassTestProcessorBase* AddElementObserver = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
		AddElementObserver->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		AddElementObserver->ForEachEntityChunkExecutionFunction = [this](FMassExecutionContext& Context)
			{
				AddElementObservations.Append(Context.GetEntities().GetData(), Context.GetEntities().Num());
			};
		EntityManager->GetObserverManager().AddObserverInstance(FTestFragment_Float::StaticStruct(), EMassObservedOperationFlags::AddElement, AddElementObserver);

		TArray<FMassEntityHandle> CreatedEntities;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			{
				TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(IntsArchetype, 2, CreatedEntities);
			}
			EntityManager->AddFragmentToEntity(CreatedEntities[0], FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("Nothing is delivered while the lock is alive", Observations.Num() + AddElementObservations.Num(), 0);
		}
		AITEST_EQUAL("The Add observer hears the created entity once, through its Create replay", CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]), 1);
		AITEST_EQUAL("The AddElement-only observer hears the added fragment once", AddElementObservations.Num(), 1);
		AITEST_EQUAL("For the created entity", AddElementObservations[0], CreatedEntities[0]);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAddElementOnlyObserverHearsACreatedEntitysAdd, "System.Mass.Observer.LockDelivery.AddElementOnlyObserverHearsACreatedEntitysAdd");

/**
 * A drained observer that releases the last holder of the lock must not run the release replay under the caller's removal.
 * The release is parked until the notification returns; the removal is still delivered before the data goes.
 */
struct FDrainedObserverReleasingTheLastHolderDefersTheRelease : FDeliveryTestBase
{
	// the observer lambda outlives InstantTest, so the lock it releases and what it records live on the fixture
	TSharedPtr<FMassObserverManager::FObserverLock> Holder;
	bool bLockedDuringAdd = false;

	virtual void TearDown() override
	{
		// a failed assertion above would otherwise tear the entity manager down under a live lock
		Holder.Reset();
		FDeliveryTestBase::TearDown();
	}

	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);
		Observations.Reset();

		Holder = EntityManager->GetOrMakeObserversLock().ToSharedPtr();
		AddObserver->ForEachEntityChunkExecutionFunction = [this](FMassExecutionContext& Context)
			{
				bLockedDuringAdd = Context.GetEntityManagerChecked().GetObserverManager().IsLocked();
				// the observer drops the last external holder while the drain runs it
				Holder.Reset();
				for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
				{
					Observations.Add({EMassObservedOperationFlags::Add, Context.GetEntity(EntityIt), 0.f});
				}
			};

		EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());
		EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entity).Value = 8.f;
		AITEST_EQUAL("The Add is buffered", Observations.Num(), 0);

		EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Float::StaticStruct());

		AITEST_EQUAL("The drained Add and the Remove are delivered, nothing more", Observations.Num(), 2);
		AITEST_EQUAL("Add first", Observations[0].Operation, EMassObservedOperationFlags::Add);
		AITEST_TRUE("The Add observer ran while the lock was still alive", bLockedDuringAdd);
		AITEST_EQUAL("Then the Remove", Observations[1].Operation, EMassObservedOperationFlags::Remove);
		AITEST_EQUAL("With the value about to be removed", Observations[1].Value, 8.f);
		AITEST_FALSE("The parked lock was released once the notification returned", EntityManager->GetObserverManager().IsLocked());
		AITEST_TRUE("The entity is intact", EntityManager->IsEntityValid(Entity));
		AITEST_NULL("The fragment is gone", EntityManager->GetFragmentDataPtr<FTestFragment_Float>(Entity));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDrainedObserverReleasingTheLastHolderDefersTheRelease, "System.Mass.Observer.LockDelivery.DrainedObserverReleasingTheLastHolderDefersTheRelease");

/**
 * Under a live creation context the Create entry stays unreplayed, so the drain keeps its own cursor.
 * Each removal still drains exactly the Adds buffered since the previous one, none twice, none skipped.
 */
struct FRepeatedDrainsUnderALiveCreationContextSendEachAddOnce : FDeliveryTestBase
{
	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		const FMassEntityHandle First = EntityManager->CreateEntity(IntsArchetype);
		const FMassEntityHandle Second = EntityManager->CreateEntity(IntsArchetype);
		Observations.Reset();

		TArray<FMassEntityHandle> CreatedEntities;
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(IntsArchetype, 1, CreatedEntities);

			EntityManager->AddFragmentToEntity(First, FTestFragment_Float::StaticStruct());
			EntityManager->GetFragmentDataChecked<FTestFragment_Float>(First).Value = 1.f;
			AITEST_EQUAL("The first Add is buffered behind the pending Create", Observations.Num(), 0);
			EntityManager->RemoveFragmentFromEntity(First, FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("The first removal drains its Add and is delivered", Observations.Num(), 2);
			AITEST_EQUAL("Add first", Observations[0].Operation, EMassObservedOperationFlags::Add);
			AITEST_EQUAL("Remove second, with the value", Observations[1].Value, 1.f);

			EntityManager->AddFragmentToEntity(Second, FTestFragment_Float::StaticStruct());
			EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Second).Value = 2.f;
			AITEST_EQUAL("The second Add is buffered", Observations.Num(), 2);
			EntityManager->RemoveFragmentFromEntity(Second, FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("The second removal drains only the second Add and is delivered", Observations.Num(), 4);
			AITEST_EQUAL("For the second entity", Observations[2].Entity, Second);
			AITEST_EQUAL("Add", Observations[2].Operation, EMassObservedOperationFlags::Add);
			AITEST_EQUAL("Then its Remove, with the value", Observations[3].Value, 2.f);
			AITEST_EQUAL("The first entity's Add was not sent again", CountObservations(EMassObservedOperationFlags::Add, First), 1);
		}
		AITEST_EQUAL("Releasing the context delivers only the Create", Observations.Num(), 4);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRepeatedDrainsUnderALiveCreationContextSendEachAddOnce, "System.Mass.Observer.LockDelivery.RepeatedDrainsUnderALiveCreationContextSendEachAddOnce");

/** An observer that takes a lock during a release replay: the entries not yet replayed move to that lock and go out at its release. */
struct FLockTakenDuringReplayBase : FDeliveryTestBase
{
	TSharedPtr<FMassObserverManager::FObserverLock> LockTakenByObserver;
	bool bLockTaken = false;

	virtual bool SetUp() override
	{
		if (FDeliveryTestBase::SetUp() == false)
		{
			return false;
		}
		// the Add observer takes a lock the first time it runs and keeps it until the test releases it
		AddObserver->ForEachEntityChunkExecutionFunction = [ObservationsPtr = &Observations, &LockTakenByObserver = LockTakenByObserver, &bLockTaken = bLockTaken](FMassExecutionContext& Context)
			{
				if (bLockTaken == false)
				{
					bLockTaken = true;
					LockTakenByObserver = Context.GetEntityManagerChecked().GetOrMakeObserversLock().ToSharedPtr();
				}
				for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
				{
					ObservationsPtr->Add({EMassObservedOperationFlags::Add, Context.GetEntity(EntityIt), 0.f});
				}
			};
		return true;
	}

	virtual void TearDown() override
	{
		// a failed assertion above leaves the observer's lock alive
		// the entity manager must not be torn down under it
		LockTakenByObserver.Reset();
		FDeliveryTestBase::TearDown();
	}
};

struct FCreatePendingWhenAnObserverTakesALockMovesToThatLock : FLockTakenDuringReplayBase
{
	virtual bool InstantTest() override
	{
		// the handoff does not depend on the console variable
		// pinned off so the spec reads the same as its sibling below
		FScopedDeliverRemovalsUnderLock DeliverRemovals(/*bEnable=*/false);
		TArray<FMassEntityHandle> FirstBatch;
		TArray<FMassEntityHandle> SecondBatch;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			// two Create entries: each context is released before the next batch, so the second batch is not appended to the first entry
			{
				TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsArchetype, 1, FirstBatch);
			}
			{
				TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsArchetype, 1, SecondBatch);
			}
		}
		AITEST_TRUE("The observer took a lock while the first Create was replayed", LockTakenByObserver.IsValid());
		AITEST_EQUAL("The first batch is notified by the release replay", CountObservations(EMassObservedOperationFlags::Add, FirstBatch[0]), 1);
		AITEST_EQUAL("The second batch waits for the lock the observer took", CountObservations(EMassObservedOperationFlags::Add, SecondBatch[0]), 0);

		LockTakenByObserver.Reset();
		AITEST_EQUAL("Releasing that lock notifies the second batch once", CountObservations(EMassObservedOperationFlags::Add, SecondBatch[0]), 1);
		AITEST_EQUAL("No other notification is delivered", Observations.Num(), 2);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCreatePendingWhenAnObserverTakesALockMovesToThatLock, "System.Mass.Observer.LockDelivery.CreatePendingWhenAnObserverTakesALockMovesToThatLock");

/** The Create dedup survives a hand-off: the replayed Create's entities travel with the moved entries, so the moved Add is still skipped for them. */
struct FAddOnCreatedEntityIsNotDuplicatedWhenAnObserverTakesALock : FLockTakenDuringReplayBase
{
	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals;
		TArray<FMassEntityHandle> CreatedEntities;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			{
				TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(IntsArchetype, 2, CreatedEntities);
			}
			// buffer: Create(both), Add(Float on the first); the Create replay runs the Add observer, which takes a lock, and the Add entry moves to it
			EntityManager->AddFragmentToEntity(CreatedEntities[0], FTestFragment_Float::StaticStruct());
		}
		AITEST_TRUE("The observer took a lock while the Create was replayed", LockTakenByObserver.IsValid());
		AITEST_EQUAL("The created entity is notified once by the Create replay", CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]), 1);

		LockTakenByObserver.Reset();
		AITEST_EQUAL("Releasing that lock does not notify it again", CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]), 1);
		AITEST_EQUAL("No other notification is delivered", Observations.Num(), 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAddOnCreatedEntityIsNotDuplicatedWhenAnObserverTakesALock, "System.Mass.Observer.LockDelivery.AddOnCreatedEntityIsNotDuplicatedWhenAnObserverTakesALock");

/**
 * An entity whose Create is still buffered is owed no Remove in the buffered regime either: its Create replay carries the final composition.
 * The pending Create moves to the lock an observer takes and is delivered once there, with no removal before or after it.
 */
struct FRemovalOnAPendingCreateIsSkippedInTheBufferedRegime : FLockTakenDuringReplayBase
{
	virtual bool InstantTest() override
	{
		// a Remove observer for the tag whose query does not require the tag, so it matches after the removal too
		// recorded as RemoveElement to tell it apart from the fixture's Float remove observer
		UMassTestProcessorBase* TagRemoveObserver = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
		TagRemoveObserver->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
		TagRemoveObserver->ForEachEntityChunkExecutionFunction = [ObservationsPtr = &Observations](FMassExecutionContext& Context)
			{
				for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
				{
					ObservationsPtr->Add({EMassObservedOperationFlags::RemoveElement, Context.GetEntity(EntityIt), 0.f});
				}
			};
		EntityManager->GetObserverManager().AddObserverInstance(FTestTag_A::StaticStruct(), EMassObservedOperationFlags::RemoveElement, TagRemoveObserver);

		FScopedDeliverRemovalsUnderLock DeliverRemovals(/*bEnable=*/false);

		TArray<FMassEntityHandle> FirstBatch;
		TArray<FMassEntityHandle> SecondBatch;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			{
				TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsArchetype, 1, FirstBatch);
			}
			{
				TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsArchetype, 1, SecondBatch);
			}
			// buffer: Create(first), Create(second); the tag removal on the second entity is skipped, its Create is pending
			// nothing observes the tag Add, so it buffers no entry
			EntityManager->AddTagToEntity(SecondBatch[0], FTestTag_A::StaticStruct());
			EntityManager->RemoveTagFromEntity(SecondBatch[0], FTestTag_A::StaticStruct());
			AITEST_EQUAL("Nothing is delivered while the lock is alive", Observations.Num(), 0);
		}
		AITEST_TRUE("The observer took a lock while the first Create was replayed", LockTakenByObserver.IsValid());
		AITEST_EQUAL("The second batch's Create waits for the lock the observer took", CountObservations(EMassObservedOperationFlags::Add, SecondBatch[0]), 0);

		LockTakenByObserver.Reset();
		AITEST_EQUAL("Releasing that lock notifies the second batch's Create once", CountObservations(EMassObservedOperationFlags::Add, SecondBatch[0]), 1);
		AITEST_EQUAL("The tag removal is never delivered: the Create replay carried the final composition", CountObservations(EMassObservedOperationFlags::RemoveElement, SecondBatch[0]), 0);
		AITEST_EQUAL("No other notification is delivered", Observations.Num(), 2);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FRemovalOnAPendingCreateIsSkippedInTheBufferedRegime, "System.Mass.Observer.LockDelivery.RemovalOnAPendingCreateIsSkippedInTheBufferedRegime");

/** In the buffered regime a batch removal is narrowed to the entities not being created before it is buffered, like the immediate regime narrows before delivering. */
struct FBufferedBatchRemovalLeavesOutEntitiesBeingCreated : FDeliveryTestBase
{
	// the observer lambda outlives InstantTest, so what it records lives on the fixture
	TArray<FMassEntityHandle> LateRemoveObservations;

	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals(/*bEnable=*/false);
		// a Remove observer whose query does not require the removed fragment, so it still matches after the buffered removal replays
		UMassTestProcessorBase* LateRemoveObserver = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
		LateRemoveObserver->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		LateRemoveObserver->ForEachEntityChunkExecutionFunction = [this](FMassExecutionContext& Context)
			{
				LateRemoveObservations.Append(Context.GetEntities().GetData(), Context.GetEntities().Num());
			};
		EntityManager->GetObserverManager().AddObserverInstance(FTestFragment_Float::StaticStruct(), EMassObservedOperationFlags::Remove, LateRemoveObserver);

		const FMassEntityHandle Existing = EntityManager->CreateEntity(FloatsIntsArchetype);
		TArray<FMassEntityHandle> CreatedEntities;
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			{
				TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsIntsArchetype, 1, CreatedEntities);
			}
			// one batch over both: the created entity's Create is still buffered
			const TArray<FMassEntityHandle> Both = {Existing, CreatedEntities[0]};
			TArray<FMassArchetypeEntityCollection> Collections;
			UE::Mass::Utils::CreateEntityCollections(*EntityManager, Both, FMassArchetypeEntityCollection::FoldDuplicates, Collections);
			FMassElementBitSet ElementsToRemove;
			ElementsToRemove.Add(FTestFragment_Float::StaticStruct());
			EntityManager->BatchChangeCompositionForEntities(Collections, FMassElementBitSet(), ElementsToRemove);
			AITEST_EQUAL("Nothing is delivered while the lock is alive", LateRemoveObservations.Num(), 0);
		}
		AITEST_EQUAL("The buffered removal replays for the existing entity only", LateRemoveObservations.Num(), 1);
		AITEST_EQUAL("For the existing entity", LateRemoveObservations[0], Existing);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBufferedBatchRemovalLeavesOutEntitiesBeingCreated, "System.Mass.Observer.LockDelivery.BufferedBatchRemovalLeavesOutEntitiesBeingCreated");

/**
 * Releasing a lock replays every buffered notification through one processing context.
 * Each replayed notification must reach its observers with its own operation, not the first replayed one's.
 */
struct FReplayedNotificationsCarryTheirOwnOperation : FDeliveryTestBase
{
	struct FReplayedRun
	{
		EMassObservedOperation ObserverOperation = EMassObservedOperation::MAX;
		EMassObservedOperation ContextOperation = EMassObservedOperation::MAX;
		bool bContextValid = false;
	};

	// the observer lambdas outlive InstantTest, so what they record lives on the fixture
	TArray<FReplayedRun> Runs;

	void MakeRecordingObserver(const EMassObservedOperation Operation, const EMassObservedOperationFlags OperationFlags)
	{
		UMassTestProcessorBase* Observer = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
		// the query does not require the observed fragment, so the Remove observer still matches after the buffered removal replays
		Observer->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		Observer->ExecutionFunction = [this, Operation](FMassEntityManager&, FMassExecutionContext& Context)
			{
				FReplayedRun& Run = Runs.AddDefaulted_GetRef();
				Run.ObserverOperation = Operation;
				if (const FMassObserverExecutionContext* ObserverContext = Context.GetAuxData().GetPtr<FMassObserverExecutionContext>())
				{
					Run.ContextOperation = ObserverContext->GetOperationType();
					Run.bContextValid = ObserverContext->IsValid();
				}
			};
		EntityManager->GetObserverManager().AddObserverInstance(FTestFragment_Float::StaticStruct(), OperationFlags, Observer);
	}

	virtual bool InstantTest() override
	{
		FScopedDeliverRemovalsUnderLock DeliverRemovals(/*bEnable=*/false);
		MakeRecordingObserver(EMassObservedOperation::AddElement, EMassObservedOperationFlags::AddElement);
		MakeRecordingObserver(EMassObservedOperation::RemoveElement, EMassObservedOperationFlags::RemoveElement);

		const FMassEntityHandle GainingFloat = EntityManager->CreateEntity(IntsArchetype);
		const FMassEntityHandle LosingFloat = EntityManager->CreateEntity(FloatsIntsArchetype);
		Runs.Reset();
		{
			TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
			EntityManager->AddFragmentToEntity(GainingFloat, FTestFragment_Float::StaticStruct());
			EntityManager->RemoveFragmentFromEntity(LosingFloat, FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("Both operations are buffered by the lock", Runs.Num(), 0);
		}

		AITEST_EQUAL("Releasing the lock replays both operations", Runs.Num(), 2);
		for (const FReplayedRun& Run : Runs)
		{
			AITEST_TRUE("The replayed observer sees a valid observer context", Run.bContextValid);
			AITEST_EQUAL("The replayed observer sees its own operation", Run.ContextOperation, Run.ObserverOperation);
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FReplayedNotificationsCarryTheirOwnOperation, "System.Mass.Observer.LockDelivery.ReplayedNotificationsCarryTheirOwnOperation");

} // namespace UE::Mass::Test::ObserverLockDelivery

UE_ENABLE_OPTIMIZATION_SHIP
