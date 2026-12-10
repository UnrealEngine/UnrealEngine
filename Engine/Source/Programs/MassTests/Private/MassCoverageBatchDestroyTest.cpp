// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "MassArchetypeData.h"

#include "Mass/ArchetypeTypes.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ObserverManager.h"
#include "Mass/ObserverNotificationTypes.h"
#include "Misc/NotNull.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

// FMassEntityManager::BatchDestroyEntities contract:
//
//   * Removal observers are notified once per affected archetype, not once per entity.
//   * Duplicated handles in the input are folded - each entity is destroyed and observed once.
//   * Reserved entities (valid handles, no archetype) are released without observer notification.
//   * Stale handles are skipped.
//   * Commands pushed by removal observers get executed.
//   * Each notification carries its own archetype's types in operation, and each observer runs with its own type current.

struct FBatchDestroyFixture : FMassLLTEntityFixture
{
	UMassLLTProcessorBase* ObserverProcessor = nullptr;
	TArray<FMassEntityHandle> NotifiedEntities;
	int32 ObserverRunCount = 0;
	bool bObserverCommandsFlushed = false;

	FBatchDestroyFixture()
	{
		// Observes removal of FTestFragment_Int, which both IntsArchetype and FloatsIntsArchetype contain,
		// so destroying entities of either archetype triggers it.
		ObserverProcessor = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
		ObserverProcessor->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		ObserverProcessor->ExecutionFunction = [this](FMassEntityManager&, FMassExecutionContext& Context)
		{
			++ObserverRunCount;
			ObserverProcessor->EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& ChunkContext)
				{
					NotifiedEntities.Append(ChunkContext.GetEntities().GetData(), ChunkContext.GetEntities().Num());
				});
			Context.Defer().PushCommand<FMassDeferredSetCommand>([this](FMassEntityManager&)
				{
					bObserverCommandsFlushed = true;
				});
		};

		EntityManager->GetObserverManager().AddObserverInstance(FTestFragment_Int::StaticStruct(), EMassObservedOperationFlags::Remove, ObserverProcessor);
	}
};

TEST_CASE_METHOD(FBatchDestroyFixture, "Mass::Coverage::BatchDestroy::ObserverRunsOncePerArchetype", "[Mass][Coverage][BatchDestroy][Observer]")
{
	REQUIRE(EntityManager);

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, 3, Entities);
	EntityManager->BatchCreateEntities(FloatsIntsArchetype, 3, Entities);

	EntityManager->BatchDestroyEntities(Entities);

	INFO("Every destroyed entity gets observed");
	CHECK(NotifiedEntities.Num() == Entities.Num());
	INFO("Removal observer runs once per affected archetype");
	CHECK(ObserverRunCount == 2);
	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Destroyed handle no longer validates");
		CHECK_FALSE(EntityManager->IsEntityValid(Entity));
	}

	EntityManager->FlushCommands();
	INFO("Commands pushed by the removal observer got executed");
	CHECK(bObserverCommandsFlushed);
}

TEST_CASE_METHOD(FBatchDestroyFixture, "Mass::Coverage::BatchDestroy::DuplicateHandlesAreFolded", "[Mass][Coverage][BatchDestroy][Observer]")
{
	REQUIRE(EntityManager);

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, 3, Entities);

	const TArray<FMassEntityHandle> WithDuplicates = { Entities[0], Entities[1], Entities[1], Entities[2], Entities[0] };
	EntityManager->BatchDestroyEntities(WithDuplicates);

	INFO("Each unique entity gets observed exactly once");
	CHECK(NotifiedEntities.Num() == Entities.Num());
	for (const FMassEntityHandle& Entity : Entities)
	{
		INFO("Destroyed handle no longer validates");
		CHECK_FALSE(EntityManager->IsEntityValid(Entity));
	}
}

TEST_CASE_METHOD(FBatchDestroyFixture, "Mass::Coverage::BatchDestroy::ReservedOnlyInput", "[Mass][Coverage][BatchDestroy][Observer]")
{
	REQUIRE(EntityManager);

	TArray<FMassEntityHandle> Reserved;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Reserved.Add(EntityManager->ReserveEntity());
	}

	EntityManager->BatchDestroyEntities(Reserved);

	INFO("Reserved entities trigger no removal observers");
	CHECK(ObserverRunCount == 0);
	for (const FMassEntityHandle& Entity : Reserved)
	{
		INFO("Released reservation no longer validates");
		CHECK_FALSE(EntityManager->IsEntityValid(Entity));
	}
}

TEST_CASE_METHOD(FBatchDestroyFixture, "Mass::Coverage::BatchDestroy::MixedBuiltReservedStale", "[Mass][Coverage][BatchDestroy][Observer]")
{
	REQUIRE(EntityManager);

	TArray<FMassEntityHandle> Built;
	EntityManager->BatchCreateEntities(IntsArchetype, 2, Built);

	const FMassEntityHandle Reserved = EntityManager->ReserveEntity();

	FMassEntityHandle Stale = EntityManager->CreateEntity(IntsArchetype);
	EntityManager->DestroyEntity(Stale);
	NotifiedEntities.Reset();
	ObserverRunCount = 0;

	const TArray<FMassEntityHandle> Mixed = { Built[0], Stale, Reserved, Built[1] };
	EntityManager->BatchDestroyEntities(Mixed);

	INFO("Only the built entities get observed");
	CHECK(NotifiedEntities.Num() == Built.Num());
	INFO("Single archetype means a single observer run");
	CHECK(ObserverRunCount == 1);
	INFO("Built handle no longer validates");
	CHECK_FALSE(EntityManager->IsEntityValid(Built[0]));
	INFO("Built handle no longer validates");
	CHECK_FALSE(EntityManager->IsEntityValid(Built[1]));
	INFO("Reserved handle no longer validates");
	CHECK_FALSE(EntityManager->IsEntityValid(Reserved));
	INFO("Stale handle still doesn't validate");
	CHECK_FALSE(EntityManager->IsEntityValid(Stale));
}

TEST_CASE_METHOD(FBatchDestroyFixture, "Mass::Coverage::BatchDestroy::EmptyAndAllStaleInput", "[Mass][Coverage][BatchDestroy][Observer]")
{
	REQUIRE(EntityManager);

	EntityManager->BatchDestroyEntities(TConstArrayView<FMassEntityHandle>());
	INFO("Empty input is a no-op");
	CHECK(ObserverRunCount == 0);

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, 2, Entities);
	EntityManager->BatchDestroyEntities(Entities);
	INFO("Destroying live entities notifies observers");
	CHECK(ObserverRunCount == 1);

	// destroying the same, now stale, handles again is a clean no-op
	ObserverRunCount = 0;
	EntityManager->BatchDestroyEntities(Entities);
	INFO("All-stale input is a no-op");
	CHECK(ObserverRunCount == 0);
}

namespace
{
	struct FBatchDestroyObservedRun
	{
		TArray<const UScriptStruct*> TypesInOperation;
		const UScriptStruct* CurrentType = nullptr;
	};

	void AddBatchDestroyRecordingObserver(const TSharedPtr<FMassEntityManager>& EntityManager, TNotNull<const UScriptStruct*> ObservedType
		, TArray<FBatchDestroyObservedRun>& Runs)
	{
		UMassLLTProcessorBase* Observer = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
		Observer->ExecutionFunction = [&Runs](FMassEntityManager&, FMassExecutionContext& Context)
		{
			FBatchDestroyObservedRun& Run = Runs.AddDefaulted_GetRef();
			if (const FMassObserverExecutionContext* ObserverContext = Context.GetAuxData().GetPtr<FMassObserverExecutionContext>())
			{
				Run.TypesInOperation.Append(ObserverContext->GetTypesInOperation());
				Run.CurrentType = ObserverContext->IsValid() ? ObserverContext->GetCurrentType() : nullptr;
			}
		};
		EntityManager->GetObserverManager().AddObserverInstance(ObservedType, EMassObservedOperationFlags::Remove, Observer);
	}

	// notification order follows the entity collections, which is not part of the contract, so runs are keyed by their type count
	const FBatchDestroyObservedRun* FindBatchDestroyRunWithTypeCount(const TArray<FBatchDestroyObservedRun>& Runs, const int32 TypeCount)
	{
		return Runs.FindByPredicate([TypeCount](const FBatchDestroyObservedRun& Run)
			{
				return Run.TypesInOperation.Num() == TypeCount;
			});
	}
} // namespace

/**
 * One BatchDestroyEntities call over two archetypes notifies the removal observers once per archetype through a single processing context.
 * Each notification must reach the processors with its own types in operation, the later archetype carrying more observed types than the first,
 * and each single-type observer must run with its own type as the current one.
 */
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::BatchDestroy::TypesInOperationFollowEachArchetype", "[Mass][Coverage][BatchDestroy][Observer]")
{
	REQUIRE(EntityManager);

	const UScriptStruct* IntType = FTestFragment_Int::StaticStruct();
	const UScriptStruct* FloatType = FTestFragment_Float::StaticStruct();
	TArray<FBatchDestroyObservedRun> IntObserverRuns;
	TArray<FBatchDestroyObservedRun> FloatObserverRuns;
	AddBatchDestroyRecordingObserver(EntityManager, IntType, IntObserverRuns);
	AddBatchDestroyRecordingObserver(EntityManager, FloatType, FloatObserverRuns);

	// the archetype with the single observed type first, so the second notification carries more types than the first
	TArray<FMassEntityHandle> Entities;
	Entities.Add(EntityManager->CreateEntity(IntsArchetype));
	Entities.Add(EntityManager->CreateEntity(FloatsIntsArchetype));
	EntityManager->BatchDestroyEntities(Entities);

	INFO("The int observer runs once per archetype");
	CHECK(IntObserverRuns.Num() == 2);
	INFO("The float observer runs for the floats and ints archetype only");
	REQUIRE(FloatObserverRuns.Num() == 1);

	const FBatchDestroyObservedRun* IntsRun = FindBatchDestroyRunWithTypeCount(IntObserverRuns, 1);
	INFO("The ints archetype reports its one observed type");
	REQUIRE(IntsRun != nullptr);
	INFO("The ints archetype reports the int fragment");
	CHECK(IntsRun->TypesInOperation.Contains(IntType));
	INFO("The int observer runs with the int fragment current for the ints archetype");
	CHECK(IntsRun->CurrentType == IntType);

	const FBatchDestroyObservedRun* FloatsIntsRunForInt = FindBatchDestroyRunWithTypeCount(IntObserverRuns, 2);
	INFO("The floats and ints archetype reports both observed types to the int observer");
	REQUIRE(FloatsIntsRunForInt != nullptr);
	INFO("The floats and ints archetype reports the float fragment to the int observer");
	CHECK(FloatsIntsRunForInt->TypesInOperation.Contains(FloatType));
	INFO("The int observer runs with the int fragment current for the floats and ints archetype");
	CHECK(FloatsIntsRunForInt->CurrentType == IntType);

	const FBatchDestroyObservedRun& FloatsIntsRunForFloat = FloatObserverRuns[0];
	INFO("The floats and ints archetype reports both observed types to the float observer");
	CHECK(FloatsIntsRunForFloat.TypesInOperation.Num() == 2);
	INFO("The float observer runs with the float fragment current");
	CHECK(FloatsIntsRunForFloat.CurrentType == FloatType);
}

// Fills two exactly-full chunks of FloatsArchetype for the whole-archetype destroy tests, which split and compact them per test.
struct FBatchDestroyAfterCompactionFixture : FMassLLTEntityFixture
{
	FMassArchetypeData* ArchetypeData = nullptr;
	TArray<FMassEntityHandle> Entities;
	int32 EntitiesPerChunk = 0;

	FBatchDestroyAfterCompactionFixture()
	{
		ArchetypeData = &FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		EntitiesPerChunk = ArchetypeData->GetNumEntitiesPerChunk();
		EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk * 2, Entities);
	}

	/** Destroys the whole archetype through a gathered collection and checks that every entity and chunk is gone. */
	void DestroyWholeArchetypeAndVerify()
	{
		EntityManager->BatchDestroyEntityChunks(FMassArchetypeEntityCollection(FloatsArchetype));
		INFO("Destroying the whole archetype leaves no entities");
		CHECK(ArchetypeData->GetNumEntities() == 0);
		INFO("Destroying the whole archetype leaves no chunks");
		CHECK(ArchetypeData->GetChunkCount() == 0);
		for (const FMassEntityHandle& Entity : Entities)
		{
			INFO("Every handle is released");
			CHECK_FALSE(EntityManager->IsEntityValid(Entity));
		}
	}
};

/**
 * Destroying a whole-archetype collection after compaction emptied the last chunk releases every entity without an ensure.
 * A collection gathered over an archetype ending in an empty chunk holds a range for it, which the removal of an earlier chunk
 * could otherwise trim away before the range was reached.
 */
TEST_CASE_METHOD(FBatchDestroyAfterCompactionFixture, "Mass::Coverage::BatchDestroy::WholeArchetypeAfterCompaction"
	, "[Mass][Coverage][BatchDestroy]")
{
	INFO("Test needs chunks holding at least four entities");
	REQUIRE(EntitiesPerChunk >= 4);
	INFO("Setup: two exactly-full chunks");
	CHECK(ArchetypeData->GetChunkCount() == 2);

	// Leave chunk 0 a quarter full and chunk 1 three-quarters full, so compaction drains chunk 1, the trailing one.
	const int32 Quarter = EntitiesPerChunk / 4;
	EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData(), EntitiesPerChunk - Quarter));
	EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData() + EntitiesPerChunk, Quarter));
	const int32 NumEntitiesBeforeCompaction = ArchetypeData->GetNumEntities();

	EntityManager->DoEntityCompaction(TNumericLimits<double>::Max());
	INFO("Compaction moves entities without destroying any");
	CHECK(ArchetypeData->GetNumEntities() == NumEntitiesBeforeCompaction);
	INFO("Compaction trims the trailing chunk it emptied");
	CHECK(ArchetypeData->GetChunkCount() == 1);

	DestroyWholeArchetypeAndVerify();
}

/**
 * Destroying a whole-archetype collection after compaction emptied a leading chunk releases every entity without an ensure.
 * The empty chunk stays in the array with a range of its own, which the removal of a later chunk must not trim away first.
 */
TEST_CASE_METHOD(FBatchDestroyAfterCompactionFixture, "Mass::Coverage::BatchDestroy::WholeArchetypeAfterCompactionEmptiedLeadingChunk"
	, "[Mass][Coverage][BatchDestroy]")
{
	INFO("Test needs chunks holding at least four entities");
	REQUIRE(EntitiesPerChunk >= 4);
	INFO("Setup: two exactly-full chunks");
	CHECK(ArchetypeData->GetChunkCount() == 2);

	// Leave chunk 0 three-quarters full and chunk 1 a quarter full, so compaction drains chunk 0, the leading one.
	const int32 Quarter = EntitiesPerChunk / 4;
	EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData(), Quarter));
	EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData() + EntitiesPerChunk, EntitiesPerChunk - Quarter));

	EntityManager->DoEntityCompaction(TNumericLimits<double>::Max());
	INFO("Compaction keeps the emptied leading chunk in the array");
	CHECK(ArchetypeData->GetChunkCount() == 2);
	INFO("Compaction leaves one chunk populated");
	CHECK(ArchetypeData->GetNonEmptyChunkCount() == 1);

	DestroyWholeArchetypeAndVerify();
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
