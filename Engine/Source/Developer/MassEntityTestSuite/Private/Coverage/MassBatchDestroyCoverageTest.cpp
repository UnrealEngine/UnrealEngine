// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityManager.h"
#include "MassArchetypeData.h"
#include "MassEntityTestTypes.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ObserverNotificationTypes.h"
#include "Mass/ObserverProcessor.h"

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
//   * Each notification carries its own archetype's types in operation, and each observer runs with its own type current.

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


/**
 * One BatchDestroyEntities call over two archetypes notifies the removal observers once per archetype through a single processing context.
 * Each notification must reach the processors with its own types in operation, the later archetype carrying more observed types than the first,
 * and each single-type observer must run with its own type as the current one.
 */
struct FBatchDestroy_TypesInOperationFollowEachArchetype : FEntityTestBase
{
	struct FObservedRun
	{
		TArray<const UScriptStruct*> TypesInOperation;
		const UScriptStruct* CurrentType = nullptr;
	};

	UMassTestProcessorBase* MakeRecordingObserver(TNotNull<const UScriptStruct*> ObservedType, TArray<FObservedRun>& Runs)
	{
		UMassTestProcessorBase* Observer = NewTestProcessor<UMassTestProcessorBase>(EntityManager);
		Observer->ExecutionFunction = [&Runs](FMassEntityManager&, FMassExecutionContext& Context)
		{
			FObservedRun& Run = Runs.AddDefaulted_GetRef();
			if (const FMassObserverExecutionContext* ObserverContext = Context.GetAuxData().GetPtr<FMassObserverExecutionContext>())
			{
				Run.TypesInOperation.Append(ObserverContext->GetTypesInOperation());
				Run.CurrentType = ObserverContext->IsValid() ? ObserverContext->GetCurrentType() : nullptr;
			}
		};
		EntityManager->GetObserverManager().AddObserverInstance(ObservedType, EMassObservedOperationFlags::Remove, Observer);
		return Observer;
	}

	// The notification order follows the entity collections, which is not part of the contract, so the runs are keyed by their type count.
	static const FObservedRun* FindRunWithTypeCount(const TArray<FObservedRun>& Runs, const int32 TypeCount)
	{
		return Runs.FindByPredicate([TypeCount](const FObservedRun& Run) { return Run.TypesInOperation.Num() == TypeCount; });
	}

	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		const UScriptStruct* IntType = FTestFragment_Int::StaticStruct();
		const UScriptStruct* FloatType = FTestFragment_Float::StaticStruct();
		TArray<FObservedRun> IntObserverRuns;
		TArray<FObservedRun> FloatObserverRuns;
		MakeRecordingObserver(IntType, IntObserverRuns);
		MakeRecordingObserver(FloatType, FloatObserverRuns);

		// The archetype with the single observed type first, so the second notification carries more types than the first.
		TArray<FMassEntityHandle> Entities;
		Entities.Add(EntityManager->CreateEntity(IntsArchetype));
		Entities.Add(EntityManager->CreateEntity(FloatsIntsArchetype));
		EntityManager->BatchDestroyEntities(Entities);

		AITEST_EQUAL("The int observer runs once per archetype", IntObserverRuns.Num(), 2);
		AITEST_EQUAL("The float observer runs for the floats and ints archetype only", FloatObserverRuns.Num(), 1);

		const FObservedRun* IntsRun = FindRunWithTypeCount(IntObserverRuns, 1);
		AITEST_NOT_NULL("The ints archetype reports its one observed type", IntsRun);
		AITEST_TRUE("The ints archetype reports the int fragment", IntsRun->TypesInOperation.Contains(IntType));
		AITEST_EQUAL("The int observer runs with the int fragment current for the ints archetype", IntsRun->CurrentType, IntType);

		const FObservedRun* FloatsIntsRunForInt = FindRunWithTypeCount(IntObserverRuns, 2);
		AITEST_NOT_NULL("The floats and ints archetype reports both observed types to the int observer", FloatsIntsRunForInt);
		AITEST_TRUE("The floats and ints archetype reports the float fragment to the int observer", FloatsIntsRunForInt->TypesInOperation.Contains(FloatType));
		AITEST_EQUAL("The int observer runs with the int fragment current for the floats and ints archetype", FloatsIntsRunForInt->CurrentType, IntType);

		const FObservedRun& FloatsIntsRunForFloat = FloatObserverRuns[0];
		AITEST_EQUAL("The floats and ints archetype reports both observed types to the float observer", FloatsIntsRunForFloat.TypesInOperation.Num(), 2);
		AITEST_EQUAL("The float observer runs with the float fragment current", FloatsIntsRunForFloat.CurrentType, FloatType);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBatchDestroy_TypesInOperationFollowEachArchetype, "System.Mass.Coverage.BatchDestroy.TypesInOperationFollowEachArchetype");

/** Shared setup for the whole-archetype destroy tests: two exactly-full chunks of FloatsArchetype, split and compacted per test. */
struct FBatchDestroyAfterCompactionTestBase : FEntityTestBase
{
	FMassArchetypeData* ArchetypeData = nullptr;
	TArray<FMassEntityHandle> Entities;
	int32 EntitiesPerChunk = 0;

	virtual bool SetUp() override
	{
		if (FEntityTestBase::SetUp() == false)
		{
			return false;
		}

		CA_ASSUME(EntityManager);
		ArchetypeData = &FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		EntitiesPerChunk = ArchetypeData->GetNumEntitiesPerChunk();
		AITEST_TRUE("Test needs chunks holding at least four entities", EntitiesPerChunk >= 4);

		EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk * 2, Entities);
		AITEST_EQUAL("Setup: two exactly-full chunks", ArchetypeData->GetChunkCount(), 2);
		return true;
	}

	/** Destroys the whole archetype through a gathered collection and checks that every entity and chunk is gone. */
	bool DestroyWholeArchetypeAndVerify()
	{
		EntityManager->BatchDestroyEntityChunks(FMassArchetypeEntityCollection(FloatsArchetype));
		AITEST_EQUAL("Destroying the whole archetype leaves no entities", ArchetypeData->GetNumEntities(), 0);
		AITEST_EQUAL("Destroying the whole archetype leaves no chunks", ArchetypeData->GetChunkCount(), 0);
		for (const FMassEntityHandle& Entity : Entities)
		{
			AITEST_FALSE("Every handle is released", EntityManager->IsEntityValid(Entity));
		}
		return true;
	}
};

/**
 * Destroying a whole-archetype collection after compaction emptied the last chunk releases every entity without an ensure.
 * A collection gathered over an archetype ending in an empty chunk holds a range for it, which the removal of an earlier chunk
 * could otherwise trim away before the range was reached.
 */
struct FBatchDestroy_WholeArchetypeAfterCompaction : FBatchDestroyAfterCompactionTestBase
{
	virtual bool InstantTest() override
	{
		// Leave chunk 0 a quarter full and chunk 1 three-quarters full, so compaction drains chunk 1, the trailing one.
		const int32 Quarter = EntitiesPerChunk / 4;
		EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData(), EntitiesPerChunk - Quarter));
		EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData() + EntitiesPerChunk, Quarter));
		const int32 NumEntitiesBeforeCompaction = ArchetypeData->GetNumEntities();

		EntityManager->DoEntityCompaction(TNumericLimits<double>::Max());
		AITEST_EQUAL("Compaction moves entities without destroying any", ArchetypeData->GetNumEntities(), NumEntitiesBeforeCompaction);
		AITEST_EQUAL("Compaction trims the trailing chunk it emptied", ArchetypeData->GetChunkCount(), 1);

		return DestroyWholeArchetypeAndVerify();
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBatchDestroy_WholeArchetypeAfterCompaction, "System.Mass.Coverage.BatchDestroy.WholeArchetypeAfterCompaction");

/**
 * Destroying a whole-archetype collection after compaction emptied a leading chunk releases every entity without an ensure.
 * The empty chunk stays in the array with a range of its own, which the removal of a later chunk must not trim away first.
 */
struct FBatchDestroy_WholeArchetypeAfterCompactionEmptiedLeadingChunk : FBatchDestroyAfterCompactionTestBase
{
	virtual bool InstantTest() override
	{
		// Leave chunk 0 three-quarters full and chunk 1 a quarter full, so compaction drains chunk 0, the leading one.
		const int32 Quarter = EntitiesPerChunk / 4;
		EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData(), Quarter));
		EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData() + EntitiesPerChunk, EntitiesPerChunk - Quarter));

		EntityManager->DoEntityCompaction(TNumericLimits<double>::Max());
		AITEST_EQUAL("Compaction keeps the emptied leading chunk in the array", ArchetypeData->GetChunkCount(), 2);
		AITEST_EQUAL("Compaction leaves one chunk populated", ArchetypeData->GetNonEmptyChunkCount(), 1);

		return DestroyWholeArchetypeAndVerify();
	}
};
IMPLEMENT_AI_INSTANT_TEST(FBatchDestroy_WholeArchetypeAfterCompactionEmptiedLeadingChunk
	, "System.Mass.Coverage.BatchDestroy.WholeArchetypeAfterCompactionEmptiedLeadingChunk");

} // namespace UE::Mass::Test::Coverage

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
