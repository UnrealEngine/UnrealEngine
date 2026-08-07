// Copyright Epic Games, Inc. All Rights Reserved.

#include "AITestsCommon.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityManager.h"
#include "MassEntityTestTypes.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ObserverNotificationTypes.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::Coverage
{

// FMassEntityManager::BatchDestroyEntities contract:
//
//   * Removal observers are notified once per affected archetype, not once per entity.
//   * Duplicated handles in the input are folded - each entity is destroyed and observed once.
//   * Reserved entities (valid handles, no archetype) are released without observer notification.
//   * Stale handles are skipped.
//   * Commands pushed by removal observers get executed.

struct FBatchDestroyTestBase : FEntityTestBase
{
	UMassTestProcessorBase* ObserverProcessor = nullptr;
	TArray<FMassEntityHandle> NotifiedEntities;
	int32 ObserverRunCount = 0;
	bool bObserverCommandsFlushed = false;

	virtual bool SetUp() override
	{
		if (FEntityTestBase::SetUp() == false)
		{
			return false;
		}

		// Observes removal of FTestFragment_Int, which both IntsArchetype and FloatsIntsArchetype contain,
		// so destroying entities of either archetype triggers it.
		ObserverProcessor = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
		ObserverProcessor->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ObserverProcessor->ExecutionFunction = [Processor = ObserverProcessor, RunCount = &ObserverRunCount
			, Notified = &NotifiedEntities, CommandsFlushed = &bObserverCommandsFlushed](FMassEntityManager&, FMassExecutionContext& Context)
		{
			++(*RunCount);
			Processor->EntityQuery.ForEachEntityChunk(Context, [Notified](FMassExecutionContext& ChunkContext)
				{
					Notified->Append(ChunkContext.GetEntities().GetData(), ChunkContext.GetEntities().Num());
				});
			Context.Defer().PushCommand<FMassDeferredSetCommand>([CommandsFlushed](FMassEntityManager&)
				{
					*CommandsFlushed = true;
				});
		};

		EntityManager->GetObserverManager().AddObserverInstance(FTestFragment_Int::StaticStruct(), EMassObservedOperationFlags::Remove, ObserverProcessor);
		return true;
	}
};

struct FBatchDestroy_ObserverRunsOncePerArchetype : FBatchDestroyTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(IntsArchetype, 3, Entities);
		EntityManager->BatchCreateEntities(FloatsIntsArchetype, 3, Entities);

		EntityManager->BatchDestroyEntities(Entities);

		AITEST_EQUAL("Every destroyed entity gets observed", NotifiedEntities.Num(), Entities.Num());
		AITEST_EQUAL("Removal observer runs once per affected archetype", ObserverRunCount, 2);
		for (const FMassEntityHandle& Entity : Entities)
		{
			AITEST_FALSE("Destroyed handle no longer validates", EntityManager->IsEntityValid(Entity));
		}

		EntityManager->FlushCommands();
		AITEST_TRUE("Commands pushed by the removal observer got executed", bObserverCommandsFlushed);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBatchDestroy_ObserverRunsOncePerArchetype, "System.Mass.Coverage.BatchDestroy.ObserverRunsOncePerArchetype");

struct FBatchDestroy_DuplicateHandlesAreFolded : FBatchDestroyTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(IntsArchetype, 3, Entities);

		const TArray<FMassEntityHandle> WithDuplicates = { Entities[0], Entities[1], Entities[1], Entities[2], Entities[0] };
		EntityManager->BatchDestroyEntities(WithDuplicates);

		AITEST_EQUAL("Each unique entity gets observed exactly once", NotifiedEntities.Num(), Entities.Num());
		for (const FMassEntityHandle& Entity : Entities)
		{
			AITEST_FALSE("Destroyed handle no longer validates", EntityManager->IsEntityValid(Entity));
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBatchDestroy_DuplicateHandlesAreFolded, "System.Mass.Coverage.BatchDestroy.DuplicateHandlesAreFolded");

struct FBatchDestroy_ReservedOnlyInput : FBatchDestroyTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		TArray<FMassEntityHandle> Reserved;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Reserved.Add(EntityManager->ReserveEntity());
		}

		EntityManager->BatchDestroyEntities(Reserved);

		AITEST_EQUAL("Reserved entities trigger no removal observers", ObserverRunCount, 0);
		for (const FMassEntityHandle& Entity : Reserved)
		{
			AITEST_FALSE("Released reservation no longer validates", EntityManager->IsEntityValid(Entity));
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBatchDestroy_ReservedOnlyInput, "System.Mass.Coverage.BatchDestroy.ReservedOnlyInput");

struct FBatchDestroy_MixedBuiltReservedStale : FBatchDestroyTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		TArray<FMassEntityHandle> Built;
		EntityManager->BatchCreateEntities(IntsArchetype, 2, Built);

		const FMassEntityHandle Reserved = EntityManager->ReserveEntity();

		FMassEntityHandle Stale = EntityManager->CreateEntity(IntsArchetype);
		EntityManager->DestroyEntity(Stale);
		NotifiedEntities.Reset();
		ObserverRunCount = 0;

		const TArray<FMassEntityHandle> Mixed = { Built[0], Stale, Reserved, Built[1] };
		EntityManager->BatchDestroyEntities(Mixed);

		AITEST_EQUAL("Only the built entities get observed", NotifiedEntities.Num(), Built.Num());
		AITEST_EQUAL("Single archetype means a single observer run", ObserverRunCount, 1);
		AITEST_FALSE("Built handle no longer validates", EntityManager->IsEntityValid(Built[0]));
		AITEST_FALSE("Built handle no longer validates", EntityManager->IsEntityValid(Built[1]));
		AITEST_FALSE("Reserved handle no longer validates", EntityManager->IsEntityValid(Reserved));
		AITEST_FALSE("Stale handle still doesn't validate", EntityManager->IsEntityValid(Stale));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBatchDestroy_MixedBuiltReservedStale, "System.Mass.Coverage.BatchDestroy.MixedBuiltReservedStale");

struct FBatchDestroy_EmptyAndAllStaleInput : FBatchDestroyTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		EntityManager->BatchDestroyEntities(TConstArrayView<FMassEntityHandle>());
		AITEST_EQUAL("Empty input is a no-op", ObserverRunCount, 0);

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(IntsArchetype, 2, Entities);
		EntityManager->BatchDestroyEntities(Entities);
		AITEST_EQUAL("Destroying live entities notifies observers", ObserverRunCount, 1);

		// destroying the same, now stale, handles again is a clean no-op
		ObserverRunCount = 0;
		EntityManager->BatchDestroyEntities(Entities);
		AITEST_EQUAL("All-stale input is a no-op", ObserverRunCount, 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBatchDestroy_EmptyAndAllStaleInput, "System.Mass.Coverage.BatchDestroy.EmptyAndAllStaleInput");

} // namespace UE::Mass::Test::Coverage

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
