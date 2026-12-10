// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "MassObserverLockTestUtils.h"

#include "HAL/IConsoleManager.h"
#include "Mass/Element.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityUtils.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ObserverManager.h"
#include "Mass/ObserverNotificationTypes.h"
#include "Mass/ObserverProcessor.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT::ObserverLockDelivery
{
namespace
{

/**
 * Forces a boolean console variable for the scope and restores the previous value.
 * Construct the mass.observers.DeliverRemovalsUnderLock override before taking a lock:
 * a lock samples the variable once and keeps that regime for its lifetime.
 */
struct FScopedCVarOverride
{
	FScopedCVarOverride(const TCHAR* Name, const bool bValue)
		: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
	{
		// a renamed variable would leave the spec running against the ambient regime
		INFO("The overridden console variable exists");
		REQUIRE(Variable != nullptr);
		bPrevious = Variable->GetBool();
		Variable->Set(bValue, ECVF_SetByCode);
		// a higher-priority setter (e.g. the command line) silently wins over SetByCode
		INFO("The overridden console variable takes the forced value");
		REQUIRE(Variable->GetBool() == bValue);
	}

	~FScopedCVarOverride()
	{
		Variable->Set(bPrevious, ECVF_SetByCode);
	}

	IConsoleVariable* Variable = nullptr;
	bool bPrevious = false;
};

struct FScopedDeliverRemovalsUnderLock : FScopedCVarOverride
{
	explicit FScopedDeliverRemovalsUnderLock(const bool bEnable = true)
		: FScopedCVarOverride(TEXT("mass.observers.DeliverRemovalsUnderLock"), bEnable)
	{
	}
};

// FObserverLockDiagnosticCounter proves the immediate regime delivered rather than fell back to buffering, which would not otherwise fail a spec
using FDiagnosticCounter = FObserverLockDiagnosticCounter;

struct FObservation
{
	EMassObservedOperationFlags Operation;
	FMassEntityHandle Entity;
	float Value;
};

struct FDeliveryFixture : FMassLLTEntityFixture
{
	UMassLLTProcessorBase* AddObserver = nullptr;
	UMassLLTProcessorBase* RemoveObserver = nullptr;
	TArray<FObservation> Observations;

	FDeliveryFixture()
	{
		AddObserver = MakeObserver(EMassObservedOperationFlags::Add);
		RemoveObserver = MakeObserver(EMassObservedOperationFlags::Remove);
	}

	UMassLLTProcessorBase* MakeObserver(const EMassObservedOperationFlags Operation)
	{
		UMassLLTProcessorBase* Observer = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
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

/** The observer lambda outlives the test body, so what it records lives on the fixture. */
struct FFlushKeepsTheLockFixture : FDeliveryFixture
{
	bool bRemoveObservedUnderLock = false;
};

/** The observer lambda outlives the test body, so what it records lives on the fixture. */
struct FAddElementOnlyObserverFixture : FDeliveryFixture
{
	TArray<FMassEntityHandle> AddElementObservations;
};

/** The observer lambda outlives the test body, so the lock it releases and what it records live on the fixture. */
struct FDrainedObserverReleaseFixture : FDeliveryFixture
{
	TSharedPtr<FMassObserverManager::FObserverLock> Holder;
	bool bLockedDuringAdd = false;

	~FDrainedObserverReleaseFixture()
	{
		// a failed assertion would otherwise tear the entity manager down under a live lock
		Holder.Reset();
	}
};

/** An observer that takes a lock during a release replay: the entries not yet replayed move to that lock and go out at its release. */
struct FLockTakenDuringReplayFixture : FDeliveryFixture
{
	TSharedPtr<FMassObserverManager::FObserverLock> LockTakenByObserver;
	bool bLockTaken = false;

	FLockTakenDuringReplayFixture()
	{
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
	}

	~FLockTakenDuringReplayFixture()
	{
		// a failed assertion leaves the observer's lock alive
		// the entity manager must not be torn down under it
		LockTakenByObserver.Reset();
	}
};

/** The observer lambda outlives the test body, so what it records lives on the fixture. */
struct FBufferedBatchRemovalFixture : FDeliveryFixture
{
	TArray<FMassEntityHandle> LateRemoveObservations;
};

/**
 * Releasing a lock replays every buffered notification through one processing context.
 * The observer lambdas outlive the test body, so what they record lives on the fixture.
 */
struct FReplayedOperationFixture : FDeliveryFixture
{
	struct FReplayedRun
	{
		EMassObservedOperation ObserverOperation = EMassObservedOperation::MAX;
		EMassObservedOperation ContextOperation = EMassObservedOperation::MAX;
		bool bContextValid = false;
	};

	TArray<FReplayedRun> Runs;

	void MakeRecordingObserver(const EMassObservedOperation Operation, const EMassObservedOperationFlags OperationFlags)
	{
		UMassLLTProcessorBase* Observer = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
		// the query does not require the observed fragment, so the Remove observer still matches after the buffered removal replays
		Observer->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		Observer->ExecutionFunction = [RunsPtr = &Runs, Operation](FMassEntityManager&, FMassExecutionContext& Context)
			{
				FReplayedRun& Run = RunsPtr->AddDefaulted_GetRef();
				Run.ObserverOperation = Operation;
				if (const FMassObserverExecutionContext* ObserverContext = Context.GetAuxData().GetPtr<FMassObserverExecutionContext>())
				{
					Run.ContextOperation = ObserverContext->GetOperationType();
					Run.bContextValid = ObserverContext->IsValid();
				}
			};
		EntityManager->GetObserverManager().AddObserverInstance(FTestFragment_Float::StaticStruct(), OperationFlags, Observer);
	}
};

} // namespace

TEST_CASE_METHOD(FDeliveryFixture, "Mass::Observer::LockDelivery::RemoveUnderLockIsDeliveredBeforeTheMove", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;
	const FMassEntityHandle Entity = CreateFloatEntity(5.f);

	FDiagnosticCounter Reported;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Float::StaticStruct());

		INFO("The remove observer runs before RemoveFragmentFromEntity returns");
		REQUIRE(Observations.Num() == 1);
		INFO("It runs for the entity losing the fragment");
		CHECK(Observations[0].Entity == Entity);
		INFO("It reads the value about to be removed");
		CHECK(Observations[0].Value == 5.f);
		INFO("Nothing is reported as lost");
		CHECK(Reported.GetCount() == 0);
	}
	INFO("Releasing the lock delivers nothing more");
	CHECK(Observations.Num() == 1);
}

TEST_CASE_METHOD(FDeliveryFixture, "Mass::Observer::LockDelivery::DestroyUnderLockIsDeliveredBeforeTheMove", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;
	const FMassEntityHandle Entity = CreateFloatEntity(6.f);

	FDiagnosticCounter Reported;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		EntityManager->DestroyEntity(Entity);

		INFO("The remove observer runs before DestroyEntity returns");
		REQUIRE(Observations.Num() == 1);
		INFO("It reads the value about to be destroyed");
		CHECK(Observations[0].Value == 6.f);
		INFO("Nothing is reported as lost");
		CHECK(Reported.GetCount() == 0);
	}
	INFO("The entity is gone");
	CHECK_FALSE(EntityManager->IsEntityValid(Entity));
	INFO("Releasing the lock delivers nothing more");
	CHECK(Observations.Num() == 1);
}

TEST_CASE_METHOD(FDeliveryFixture, "Mass::Observer::LockDelivery::RemoveUnderCreationContextIsDelivered", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;
	const FMassEntityHandle Entity = CreateFloatEntity(7.f);

	FDiagnosticCounter Reported;
	TArray<FMassEntityHandle> CreatedEntities;
	{
		TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsArchetype, 2, CreatedEntities);
		REQUIRE(CreatedEntities.Num() == 2);
		EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Float::StaticStruct());

		INFO("The remove observer runs for the pre-existing entity before the call returns");
		CHECK(CountObservations(EMassObservedOperationFlags::Remove, Entity) == 1);
		INFO("Nothing is reported as lost");
		CHECK(Reported.GetCount() == 0);
	}
	INFO("Releasing the context delivers the created entities' Add exactly once each");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]) + CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[1]) == 2);
	INFO("No other notification is delivered");
	CHECK(Observations.Num() == 3);
}

TEST_CASE_METHOD(FDeliveryFixture, "Mass::Observer::LockDelivery::RemoveOnEntityBeingCreatedIsSkipped", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;

	FDiagnosticCounter Reported;
	const FMassEntityHandle PreExisting = CreateFloatEntity(9.f);

	TArray<FMassEntityHandle> CreatedEntities;
	{
		TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsArchetype, 2, CreatedEntities);
		REQUIRE(CreatedEntities.Num() == 2);
		EntityManager->RemoveFragmentFromEntity(CreatedEntities[0], FTestFragment_Float::StaticStruct());
		INFO("An entity still being created has had no Add yet, so it gets no Remove either");
		CHECK(Observations.Num() == 0);

		// the same call on an entity outside the creation collection is delivered: the skip is per entity, not per regime
		EntityManager->RemoveFragmentFromEntity(PreExisting, FTestFragment_Float::StaticStruct());
		INFO("The pre-existing entity's Remove is delivered");
		CHECK(CountObservations(EMassObservedOperationFlags::Remove, PreExisting) == 1);
		INFO("Nothing is reported as lost");
		CHECK(Reported.GetCount() == 0);
	}
	INFO("The Create replay notifies the entity that kept the fragment");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[1]) == 1);
	INFO("The entity that lost the fragment before its Create is never notified");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]) == 0);
	INFO("No other notification is delivered");
	CHECK(Observations.Num() == 2);
}

TEST_CASE_METHOD(FDeliveryFixture, "Mass::Observer::LockDelivery::BatchRemoveIsNarrowedToEntitiesNotBeingCreated", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;
	// entities keep an Int fragment: a batched composition change may not leave an archetype empty
	const FMassEntityHandle PreExisting = EntityManager->CreateEntity(FloatsIntsArchetype);
	EntityManager->GetFragmentDataChecked<FTestFragment_Float>(PreExisting).Value = 10.f;
	Observations.Reset();

	FDiagnosticCounter Reported;
	TArray<FMassEntityHandle> CreatedEntities;
	{
		TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsIntsArchetype, 2, CreatedEntities);
		REQUIRE(CreatedEntities.Num() == 2);

		// one batch, same archetype: a created entity and a pre-existing one
		const FMassEntityHandle Batch[] = {CreatedEntities[0], PreExisting};
		EntityManager->BatchRemoveElementFromEntities(Batch, FTestFragment_Float::StaticStruct());

		INFO("Only the pre-existing entity's Remove is delivered");
		REQUIRE(Observations.Num() == 1);
		INFO("It is the pre-existing entity");
		CHECK(Observations[0].Entity == PreExisting);
		INFO("With its value");
		CHECK(Observations[0].Value == 10.f);
		INFO("Nothing is reported as lost");
		CHECK(Reported.GetCount() == 0);
	}
	INFO("The created entity did lose the fragment");
	CHECK_FALSE(EntityManager->GetArchetypeComposition(EntityManager->GetArchetypeForEntity(CreatedEntities[0])).Contains(FTestFragment_Float::StaticStruct()));
	INFO("The Create replay notifies the entity that kept the fragment");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[1]) == 1);
	INFO("No other notification is delivered");
	CHECK(Observations.Num() == 2);
}

TEST_CASE_METHOD(FDeliveryFixture, "Mass::Observer::LockDelivery::BatchAddUnderCreationContextReplaysOnlyOutsideEntities", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;
	const FMassEntityHandle PreExisting = EntityManager->CreateEntity(IntsArchetype);
	Observations.Reset();

	TArray<FMassEntityHandle> CreatedEntities;
	{
		TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(IntsArchetype, 2, CreatedEntities);
		REQUIRE(CreatedEntities.Num() == 2);

		// one batch, same archetype: the buffered Add covers both entities, the Create replay covers the first
		const FMassEntityHandle Batch[] = {CreatedEntities[0], PreExisting};
		EntityManager->BatchAddElementToEntities(Batch, FTestFragment_Float::StaticStruct());
		INFO("Nothing is delivered while the context is alive");
		CHECK(Observations.Num() == 0);
	}
	INFO("The created entity is notified once, through its Create replay");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]) == 1);
	INFO("The pre-existing entity is notified once, through the buffered Add");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, PreExisting) == 1);
	INFO("The created entity without the fragment is not notified");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[1]) == 0);
	INFO("No other notification is delivered");
	CHECK(Observations.Num() == 2);
}

TEST_CASE_METHOD(FDeliveryFixture, "Mass::Observer::LockDelivery::AddThenRemoveUnderLockKeepsOrder", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;
	const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);
	Observations.Reset();

	FDiagnosticCounter Reported;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());
		INFO("The Add is buffered by the lock");
		CHECK(Observations.Num() == 0);
		EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entity).Value = 8.f;

		EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Float::StaticStruct());

		INFO("Add then Remove are both delivered before the removal returns");
		REQUIRE(Observations.Num() == 2);
		INFO("Add comes first");
		CHECK(Observations[0].Operation == EMassObservedOperationFlags::Add);
		INFO("The drained Add sees the value set after the Add");
		CHECK(Observations[0].Value == 8.f);
		INFO("Remove comes second");
		CHECK(Observations[1].Operation == EMassObservedOperationFlags::Remove);
		INFO("The Remove sees the value about to be removed");
		CHECK(Observations[1].Value == 8.f);
		INFO("Nothing is reported as lost");
		CHECK(Reported.GetCount() == 0);
	}
	INFO("Releasing the lock does not replay the drained Add");
	CHECK(Observations.Num() == 2);
}

TEST_CASE_METHOD(FDeliveryFixture, "Mass::Observer::LockDelivery::AddOnOtherEntityUnderCreationContextIsDeliveredOnce", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;
	const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);
	Observations.Reset();

	TArray<FMassEntityHandle> CreatedEntities;
	{
		TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsArchetype, 3, CreatedEntities);
		EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());
		INFO("Nothing is delivered while the context is alive");
		CHECK(Observations.Num() == 0);
	}
	INFO("The pre-existing entity's Add is delivered once");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, Entity) == 1);
	INFO("Three entities are created");
	CHECK(CreatedEntities.Num() == 3);
	for (const FMassEntityHandle Created : CreatedEntities)
	{
		INFO("Each created entity is notified once");
		CHECK(CountObservations(EMassObservedOperationFlags::Add, Created) == 1);
	}
	INFO("No other notification is delivered");
	CHECK(Observations.Num() == 4);
}

TEST_CASE_METHOD(FDeliveryFixture, "Mass::Observer::LockDelivery::AddOnCreatedEntityAfterContextReleaseIsNotDuplicated", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;

	TArray<FMassEntityHandle> CreatedEntities;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(IntsArchetype, 2, CreatedEntities);
		}
		REQUIRE(CreatedEntities.Num() == 2);
		// context released, lock still alive: the Add is buffered while the Create replay is still pending for the same entity
		EntityManager->AddFragmentToEntity(CreatedEntities[0], FTestFragment_Float::StaticStruct());
		INFO("Nothing is delivered while the lock is alive");
		CHECK(Observations.Num() == 0);
	}
	INFO("The created entity is notified once, through its Create replay");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]) == 1);
	INFO("The entity without the fragment is not notified");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[1]) == 0);
	INFO("No other notification is delivered");
	CHECK(Observations.Num() == 1);
}

/** The batch destroy routes deliver under a lock too, in the regime the delivery covers. */
TEST_CASE_METHOD(FDeliveryFixture, "Mass::Observer::LockDelivery::BatchDestroyUnderLockIsDeliveredBeforeTheMove", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;
	const FMassEntityHandle Entity = CreateFloatEntity(6.f);

	FDiagnosticCounter Reported;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		EntityManager->BatchDestroyEntities({Entity});

		INFO("The remove observer runs before BatchDestroyEntities returns");
		REQUIRE(Observations.Num() == 1);
		INFO("It reads the value about to be destroyed");
		CHECK(Observations[0].Value == 6.f);
		INFO("Nothing is reported as lost");
		CHECK(Reported.GetCount() == 0);
	}
	INFO("The entity is gone");
	CHECK_FALSE(EntityManager->IsEntityValid(Entity));
	INFO("Releasing the lock delivers nothing more");
	CHECK(Observations.Num() == 1);
}

/**
 * With mass.commands.LockObserversDuringFlushing the flush keeps its lock through the Remove group when the lock delivers removals,
 * so a deferred removal reaches the remove observer before the data goes and the flush's Adds stay batched.
 */
TEST_CASE_METHOD(FFlushKeepsTheLockFixture, "Mass::Observer::LockDelivery::FlushKeepsTheLockThroughRemovals", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;
	FScopedCVarOverride LockDuringFlushing(TEXT("mass.commands.LockObserversDuringFlushing"), true);

	const FMassEntityHandle Entity = CreateFloatEntity(7.f);
	RemoveObserver->ForEachEntityChunkExecutionFunction = [ObservationsPtr = &Observations, bRemoveObservedUnderLockPtr = &bRemoveObservedUnderLock](FMassExecutionContext& Context)
		{
			*bRemoveObservedUnderLockPtr = Context.GetEntityManagerChecked().GetObserverManager().IsLocked();
			const TConstArrayView<FTestFragment_Float> Floats = Context.GetFragmentView<FTestFragment_Float>();
			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				ObservationsPtr->Add({EMassObservedOperationFlags::Remove, Context.GetEntity(EntityIt), Floats[EntityIt].Value});
			}
		};

	// the Add command puts the flush in the locked groups
	// the removal lands in the Remove group, where the flush would release its lock if the lock did not deliver removals
	EntityManager->Defer().AddFragment<FTestFragment_Int>(Entity);
	EntityManager->Defer().RemoveFragment<FTestFragment_Float>(Entity);
	EntityManager->FlushCommands();

	INFO("The remove observer ran once");
	REQUIRE(CountObservations(EMassObservedOperationFlags::Remove, Entity) == 1);
	INFO("It ran while the flush still held its lock");
	CHECK(bRemoveObservedUnderLock);
	INFO("It read the value about to be removed");
	CHECK(Observations.Last().Value == 7.f);
	INFO("The fragment is gone");
	CHECK(EntityManager->GetFragmentDataPtr<FTestFragment_Float>(Entity) == nullptr);
}

/** An observer registered for AddElement alone is not part of a Create replay, so the created entity's buffered Add still reaches it. */
TEST_CASE_METHOD(FAddElementOnlyObserverFixture, "Mass::Observer::LockDelivery::AddElementOnlyObserverHearsACreatedEntitysAdd", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;
	UMassLLTProcessorBase* AddElementObserver = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
	AddElementObserver->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);
	AddElementObserver->ForEachEntityChunkExecutionFunction = [AddElementObservationsPtr = &AddElementObservations](FMassExecutionContext& Context)
		{
			AddElementObservationsPtr->Append(Context.GetEntities().GetData(), Context.GetEntities().Num());
		};
	EntityManager->GetObserverManager().AddObserverInstance(FTestFragment_Float::StaticStruct(), EMassObservedOperationFlags::AddElement, AddElementObserver);

	TArray<FMassEntityHandle> CreatedEntities;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(IntsArchetype, 2, CreatedEntities);
		}
		REQUIRE(CreatedEntities.Num() == 2);
		EntityManager->AddFragmentToEntity(CreatedEntities[0], FTestFragment_Float::StaticStruct());
		INFO("Nothing is delivered while the lock is alive");
		CHECK(Observations.Num() + AddElementObservations.Num() == 0);
	}
	INFO("The Add observer hears the created entity once, through its Create replay");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]) == 1);
	INFO("The AddElement-only observer hears the added fragment once");
	REQUIRE(AddElementObservations.Num() == 1);
	INFO("For the created entity");
	CHECK(AddElementObservations[0] == CreatedEntities[0]);
}

/**
 * A drained observer that releases the last holder of the lock must not run the release replay under the caller's removal.
 * The release is parked until the notification returns.
 * The removal is still delivered before the data goes.
 */
TEST_CASE_METHOD(FDrainedObserverReleaseFixture, "Mass::Observer::LockDelivery::DrainedObserverReleasingTheLastHolderDefersTheRelease", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;
	const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);
	Observations.Reset();

	Holder = EntityManager->GetOrMakeObserversLock().ToSharedPtr();
	AddObserver->ForEachEntityChunkExecutionFunction = [ObservationsPtr = &Observations, HolderPtr = &Holder, bLockedDuringAddPtr = &bLockedDuringAdd](FMassExecutionContext& Context)
		{
			*bLockedDuringAddPtr = Context.GetEntityManagerChecked().GetObserverManager().IsLocked();
			// the observer drops the last external holder while the drain runs it
			HolderPtr->Reset();
			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				ObservationsPtr->Add({EMassObservedOperationFlags::Add, Context.GetEntity(EntityIt), 0.f});
			}
		};

	EntityManager->AddFragmentToEntity(Entity, FTestFragment_Float::StaticStruct());
	EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entity).Value = 8.f;
	INFO("The Add is buffered");
	CHECK(Observations.Num() == 0);

	EntityManager->RemoveFragmentFromEntity(Entity, FTestFragment_Float::StaticStruct());

	INFO("The drained Add and the Remove are delivered, nothing more");
	REQUIRE(Observations.Num() == 2);
	INFO("Add first");
	CHECK(Observations[0].Operation == EMassObservedOperationFlags::Add);
	INFO("The Add observer ran while the lock was still alive");
	CHECK(bLockedDuringAdd);
	INFO("Then the Remove");
	CHECK(Observations[1].Operation == EMassObservedOperationFlags::Remove);
	INFO("With the value about to be removed");
	CHECK(Observations[1].Value == 8.f);
	INFO("The parked lock was released once the notification returned");
	CHECK_FALSE(EntityManager->GetObserverManager().IsLocked());
	INFO("The entity is intact");
	CHECK(EntityManager->IsEntityValid(Entity));
	INFO("The fragment is gone");
	CHECK(EntityManager->GetFragmentDataPtr<FTestFragment_Float>(Entity) == nullptr);
}

/**
 * Under a live creation context the Create entry stays unreplayed, so the drain keeps its own cursor.
 * Each removal still drains exactly the Adds buffered since the previous one, none twice, none skipped.
 */
TEST_CASE_METHOD(FDeliveryFixture, "Mass::Observer::LockDelivery::RepeatedDrainsUnderALiveCreationContextSendEachAddOnce", "[Mass][Observer][LockDelivery]")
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
		INFO("The first Add is buffered behind the pending Create");
		CHECK(Observations.Num() == 0);
		EntityManager->RemoveFragmentFromEntity(First, FTestFragment_Float::StaticStruct());
		INFO("The first removal drains its Add and is delivered");
		REQUIRE(Observations.Num() == 2);
		INFO("Add first");
		CHECK(Observations[0].Operation == EMassObservedOperationFlags::Add);
		INFO("Remove second, with the value");
		CHECK(Observations[1].Value == 1.f);

		EntityManager->AddFragmentToEntity(Second, FTestFragment_Float::StaticStruct());
		EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Second).Value = 2.f;
		INFO("The second Add is buffered");
		CHECK(Observations.Num() == 2);
		EntityManager->RemoveFragmentFromEntity(Second, FTestFragment_Float::StaticStruct());
		INFO("The second removal drains only the second Add and is delivered");
		REQUIRE(Observations.Num() == 4);
		INFO("For the second entity");
		CHECK(Observations[2].Entity == Second);
		INFO("Add");
		CHECK(Observations[2].Operation == EMassObservedOperationFlags::Add);
		INFO("Then its Remove, with the value");
		CHECK(Observations[3].Value == 2.f);
		INFO("The first entity's Add was not sent again");
		CHECK(CountObservations(EMassObservedOperationFlags::Add, First) == 1);
	}
	INFO("Releasing the context delivers only the Create");
	CHECK(Observations.Num() == 4);
}

TEST_CASE_METHOD(FLockTakenDuringReplayFixture, "Mass::Observer::LockDelivery::CreatePendingWhenAnObserverTakesALockMovesToThatLock", "[Mass][Observer][LockDelivery]")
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
	REQUIRE(FirstBatch.Num() == 1);
	REQUIRE(SecondBatch.Num() == 1);
	INFO("The observer took a lock while the first Create was replayed");
	CHECK(LockTakenByObserver.IsValid());
	INFO("The first batch is notified by the release replay");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, FirstBatch[0]) == 1);
	INFO("The second batch waits for the lock the observer took");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, SecondBatch[0]) == 0);

	LockTakenByObserver.Reset();
	INFO("Releasing that lock notifies the second batch once");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, SecondBatch[0]) == 1);
	INFO("No other notification is delivered");
	CHECK(Observations.Num() == 2);
}

/** The Create dedup survives a hand-off: the replayed Create's entities travel with the moved entries, so the moved Add is still skipped for them. */
TEST_CASE_METHOD(FLockTakenDuringReplayFixture, "Mass::Observer::LockDelivery::AddOnCreatedEntityIsNotDuplicatedWhenAnObserverTakesALock", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals;
	TArray<FMassEntityHandle> CreatedEntities;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(IntsArchetype, 2, CreatedEntities);
		}
		REQUIRE(CreatedEntities.Num() == 2);
		// buffer: Create(both), Add(Float on the first)
		// the Create replay runs the Add observer, which takes a lock, and the Add entry moves to it
		EntityManager->AddFragmentToEntity(CreatedEntities[0], FTestFragment_Float::StaticStruct());
	}
	INFO("The observer took a lock while the Create was replayed");
	CHECK(LockTakenByObserver.IsValid());
	INFO("The created entity is notified once by the Create replay");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]) == 1);

	LockTakenByObserver.Reset();
	INFO("Releasing that lock does not notify it again");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, CreatedEntities[0]) == 1);
	INFO("No other notification is delivered");
	CHECK(Observations.Num() == 1);
}

/**
 * An entity whose Create is still buffered is owed no Remove in the buffered regime either: its Create replay carries the final composition.
 * The pending Create moves to the lock an observer takes and is delivered once there, with no removal before or after it.
 */
TEST_CASE_METHOD(FLockTakenDuringReplayFixture, "Mass::Observer::LockDelivery::RemovalOnAPendingCreateIsSkippedInTheBufferedRegime", "[Mass][Observer][LockDelivery]")
{
	// a Remove observer for the tag whose query does not require the tag, so it matches after the removal too
	// recorded as RemoveElement to tell it apart from the fixture's Float remove observer
	UMassLLTProcessorBase* TagRemoveObserver = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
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
		REQUIRE(SecondBatch.Num() == 1);
		// buffer: Create(first), Create(second)
		// the tag removal on the second entity is skipped, its Create is pending
		// nothing observes the tag Add, so it buffers no entry
		EntityManager->AddTagToEntity(SecondBatch[0], FTestTag_A::StaticStruct());
		EntityManager->RemoveTagFromEntity(SecondBatch[0], FTestTag_A::StaticStruct());
		INFO("Nothing is delivered while the lock is alive");
		CHECK(Observations.Num() == 0);
	}
	INFO("The observer took a lock while the first Create was replayed");
	CHECK(LockTakenByObserver.IsValid());
	INFO("The second batch's Create waits for the lock the observer took");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, SecondBatch[0]) == 0);

	LockTakenByObserver.Reset();
	INFO("Releasing that lock notifies the second batch's Create once");
	CHECK(CountObservations(EMassObservedOperationFlags::Add, SecondBatch[0]) == 1);
	INFO("The tag removal is never delivered: the Create replay carried the final composition");
	CHECK(CountObservations(EMassObservedOperationFlags::RemoveElement, SecondBatch[0]) == 0);
	INFO("No other notification is delivered");
	CHECK(Observations.Num() == 2);
}

/**
 * In the buffered regime a batch removal is narrowed to the entities not being created before it is buffered,
 * like the immediate regime narrows before delivering.
 */
TEST_CASE_METHOD(FBufferedBatchRemovalFixture, "Mass::Observer::LockDelivery::BufferedBatchRemovalLeavesOutEntitiesBeingCreated", "[Mass][Observer][LockDelivery]")
{
	FScopedDeliverRemovalsUnderLock DeliverRemovals(/*bEnable=*/false);
	// a Remove observer whose query does not require the removed fragment, so it still matches after the buffered removal replays
	UMassLLTProcessorBase* LateRemoveObserver = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
	LateRemoveObserver->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
	LateRemoveObserver->ForEachEntityChunkExecutionFunction = [LateRemoveObservationsPtr = &LateRemoveObservations](FMassExecutionContext& Context)
		{
			LateRemoveObservationsPtr->Append(Context.GetEntities().GetData(), Context.GetEntities().Num());
		};
	EntityManager->GetObserverManager().AddObserverInstance(FTestFragment_Float::StaticStruct(), EMassObservedOperationFlags::Remove, LateRemoveObserver);

	const FMassEntityHandle Existing = EntityManager->CreateEntity(FloatsIntsArchetype);
	TArray<FMassEntityHandle> CreatedEntities;
	{
		TSharedRef<FMassObserverManager::FObserverLock> ObserversLock = EntityManager->GetOrMakeObserversLock();
		{
			TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(FloatsIntsArchetype, 1, CreatedEntities);
		}
		REQUIRE(CreatedEntities.Num() == 1);
		// one batch over both: the created entity's Create is still buffered
		const TArray<FMassEntityHandle> Both = {Existing, CreatedEntities[0]};
		TArray<FMassArchetypeEntityCollection> Collections;
		UE::Mass::Utils::CreateEntityCollections(*EntityManager, Both, FMassArchetypeEntityCollection::FoldDuplicates, Collections);
		FMassElementBitSet ElementsToRemove;
		ElementsToRemove.Add(FTestFragment_Float::StaticStruct());
		EntityManager->BatchChangeCompositionForEntities(Collections, FMassElementBitSet(), ElementsToRemove);
		INFO("Nothing is delivered while the lock is alive");
		CHECK(LateRemoveObservations.Num() == 0);
	}
	INFO("The buffered removal replays for the existing entity only");
	REQUIRE(LateRemoveObservations.Num() == 1);
	INFO("For the existing entity");
	CHECK(LateRemoveObservations[0] == Existing);
}

/** Each replayed notification must reach its observers with its own operation, not the first replayed one's. */
TEST_CASE_METHOD(FReplayedOperationFixture, "Mass::Observer::LockDelivery::ReplayedNotificationsCarryTheirOwnOperation", "[Mass][Observer][LockDelivery]")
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
		INFO("Both operations are buffered by the lock");
		CHECK(Runs.Num() == 0);
	}

	INFO("Releasing the lock replays both operations");
	CHECK(Runs.Num() == 2);
	for (const FReplayedRun& Run : Runs)
	{
		INFO("The replayed observer sees a valid observer context");
		CHECK(Run.bContextValid);
		INFO("The replayed observer sees its own operation");
		CHECK(Run.ContextOperation == Run.ObserverOperation);
	}
}

} // namespace UE::Mass::LLT::ObserverLockDelivery

UE_ENABLE_OPTIMIZATION_SHIP
