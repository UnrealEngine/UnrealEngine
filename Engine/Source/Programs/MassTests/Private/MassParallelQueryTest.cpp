// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "Mass/ExecutionContext.h"
#include "MassArchetypeData.h"
#include "Mass/Commands.h"

#include <atomic>


UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Query::ParallelForBasic", "[Mass][Query][Parallel]")
{
	REQUIRE(EntityManager);

	const int32 EntitiesPerChunk = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype).GetNumEntitiesPerChunk();

	const int32 NumEntitiesToCreate = 32 * EntitiesPerChunk;
	TArray<FMassEntityHandle> CreatedEntities;
	EntityManager->BatchCreateEntities(FloatsArchetype, NumEntitiesToCreate, CreatedEntities);

	FMassEntityQuery Query(EntityManager);
	Query.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);

	std::atomic<int32> EntitiesProcessed = 0;
	std::atomic<int32> ConcurrentAccess = 0;
	FCriticalSection ParallelDetectionCS;

	FMassExecutionContext Context = EntityManager->CreateExecutionContext(/*DeltaSeconds=*/0.f);
	Query.ParallelForEachEntityChunk(Context, [&ParallelDetectionCS, &EntitiesProcessed, &ConcurrentAccess](FMassExecutionContext& Context)
		{
			EntitiesProcessed += Context.GetNumEntities();

			if (ParallelDetectionCS.TryLock() == false)
			{
				++ConcurrentAccess;
				return;
			}
			FPlatformProcess::Sleep(0.01f);
		}, FMassEntityQuery::EParallelExecutionFlags::Force);

	CHECK(EntitiesProcessed.load() == NumEntitiesToCreate);
	CHECK(ConcurrentAccess.load() > 0);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Query::ParallelForCollection", "[Mass][Query][Parallel]")
{
	REQUIRE(EntityManager);

	const int32 NumEntitiesToCreate = 1000;
	TArray<FMassEntityHandle> CreatedEntities;
	EntityManager->BatchCreateEntities(FloatsArchetype, NumEntitiesToCreate, CreatedEntities);

	TArray<FMassEntityHandle> EntitiesToProcess;
	EntitiesToProcess.Reserve(NumEntitiesToCreate);

	FRandomStream RandomStream(/*Seed=*/1);
	for (FMassEntityHandle& EntityHandle : CreatedEntities)
	{
		if (RandomStream.FRand() < 0.5)
		{
			EntitiesToProcess.Add(EntityHandle);
		}
	}
	CHECK(EntitiesToProcess.Num() > 0);
	const FMassArchetypeEntityCollection EntityCollection(FloatsArchetype, EntitiesToProcess, FMassArchetypeEntityCollection::NoDuplicates);
	const int32 NumJobs = EntityCollection.GetRanges().Num();

	FMassEntityQuery Query(EntityManager);
	Query.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);

	std::atomic<int32> EntitiesProcessed = 0;
	std::atomic<int32> ConcurrentAccess = 0;
	std::atomic<int32> JobsExecuted = 0;
	FCriticalSection ParallelDetectionCS;

	FMassExecutionContext Context = EntityManager->CreateExecutionContext(/*DeltaSeconds=*/0.f);
	Context.SetEntityCollection(EntityCollection);

	Query.ParallelForEachEntityChunk(Context, [&JobsExecuted, &ParallelDetectionCS, &EntitiesProcessed, &ConcurrentAccess](FMassExecutionContext& Context)
		{
			++JobsExecuted;
			EntitiesProcessed += Context.GetNumEntities();

			if (ParallelDetectionCS.TryLock() == false)
			{
				++ConcurrentAccess;
				return;
			}
			FPlatformProcess::Sleep(0.01f);
		}, FMassEntityQuery::EParallelExecutionFlags::Force);

	CHECK(EntitiesProcessed.load() == EntitiesToProcess.Num());
	CHECK(NumJobs == JobsExecuted.load());
	CHECK(ConcurrentAccess.load() > 0);
}

/**
 * Runs Query through the parallel entry points over 32 FloatsArchetype chunks' worth of entities,
 * all referencing one FTestSharedFragment_Float value.
 * With bInCollections the entities are handed over as 8 collections.
 * @return the most callbacks observed running at once
 */
static int32 RunParallelOverOneSharedValue(FMassLLTEntityFixture& Fixture, FMassEntityQuery& Query, const bool bInCollections)
{
	FMassEntityManager& EntityManager = *Fixture.EntityManager;
	FMassArchetypeSharedFragmentValues SharedValues;
	SharedValues.Add(EntityManager.GetOrCreateSharedFragment(FTestSharedFragment_Float(0.f)));
	SharedValues.Sort();

	constexpr int32 NumChunks = 32;
	constexpr int32 ChunksPerCollection = 4;
	const int32 EntitiesPerChunk = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(Fixture.FloatsArchetype).GetNumEntitiesPerChunk();
	TArray<FMassEntityHandle> CreatedEntities;
	EntityManager.BatchCreateEntities(Fixture.FloatsArchetype, SharedValues, NumChunks * EntitiesPerChunk, CreatedEntities);

	std::atomic<int32> Running = 0;
	std::atomic<int32> MaxRunning = 0;
	std::atomic<int32> EntitiesProcessed = 0;
	auto ExecuteFunction = [&Running, &MaxRunning, &EntitiesProcessed](FMassExecutionContext& Context)
		{
			const int32 NowRunning = ++Running;
			int32 Observed = MaxRunning.load();
			while (NowRunning > Observed && !MaxRunning.compare_exchange_weak(Observed, NowRunning))
			{
			}
			EntitiesProcessed += Context.GetNumEntities();
			FPlatformProcess::Sleep(0.001f);
			--Running;
		};

	FMassExecutionContext Context = EntityManager.CreateExecutionContext(/*DeltaSeconds=*/0.f);
	if (bInCollections)
	{
		// the shared fragment type puts the entities in an archetype of their own
		const FMassArchetypeHandle Archetype = EntityManager.GetArchetypeForEntity(CreatedEntities[0]);
		TArray<FMassArchetypeEntityCollection> Collections;
		const int32 EntitiesPerCollection = ChunksPerCollection * EntitiesPerChunk;
		for (int32 FirstEntity = 0; FirstEntity < CreatedEntities.Num(); FirstEntity += EntitiesPerCollection)
		{
			Collections.Emplace(Archetype, MakeArrayView(&CreatedEntities[FirstEntity], EntitiesPerCollection)
				, FMassArchetypeEntityCollection::NoDuplicates);
		}
		Query.ParallelForEachEntityChunkInCollection(Collections, Context, ExecuteFunction, FMassEntityQuery::EParallelExecutionFlags::Force);
	}
	else
	{
		Query.ParallelForEachEntityChunk(Context, ExecuteFunction, FMassEntityQuery::EParallelExecutionFlags::Force);
	}

	INFO("Every entity is expected to have been processed");
	CHECK(EntitiesProcessed.load() == CreatedEntities.Num());
	return MaxRunning.load();
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Query::ParallelForSharedFragmentWriter", "[Mass][Query][Parallel]")
{
	REQUIRE(EntityManager);

	FMassEntityQuery Query(EntityManager);
	Query.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);

	SECTION("A writer of a shared fragment processes its chunks one at a time")
	{
		Query.AddSharedRequirement<FTestSharedFragment_Float>(EMassFragmentAccess::ReadWrite);
		CHECK(RunParallelOverOneSharedValue(*this, Query, /*bInCollections=*/false) == 1);
	}

	SECTION("An optional writer of a shared fragment processes its chunks one at a time")
	{
		Query.AddSharedRequirement<FTestSharedFragment_Float>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
		CHECK(RunParallelOverOneSharedValue(*this, Query, /*bInCollections=*/false) == 1);
	}

	SECTION("A writer of a shared fragment processes its collections one at a time")
	{
		Query.AddSharedRequirement<FTestSharedFragment_Float>(EMassFragmentAccess::ReadWrite);
		CHECK(RunParallelOverOneSharedValue(*this, Query, /*bInCollections=*/true) == 1);
	}

	SECTION("A reader of a shared fragment processes its chunks in parallel")
	{
		Query.AddSharedRequirement<FTestSharedFragment_Float>(EMassFragmentAccess::ReadOnly);
		CHECK(RunParallelOverOneSharedValue(*this, Query, /*bInCollections=*/false) > 1);
	}
}

#if WITH_MASSENTITY_DEBUG
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Query::ParallelForCommands", "[Mass][Query][Parallel][Debug]")
{
	REQUIRE(EntityManager);

	const FMassArchetypeHandle TargetArchetype = EntityManager->CreateArchetype(FloatsArchetype, { FTestFragment_Tag::StaticStruct() });

	const int32 EntitiesPerChunk = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype).GetNumEntitiesPerChunk();

	const int32 NumEntitiesToCreate = 32 * EntitiesPerChunk;
	TArray<FMassEntityHandle> CreatedEntities;
	EntityManager->BatchCreateEntities(FloatsArchetype, NumEntitiesToCreate, CreatedEntities);

	FMassEntityQuery Query(EntityManager);
	Query.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadWrite);
	Query.SetParallelCommandBufferEnabled(true);

	const int32 OriginalEntityCount = EntityManager->DebugGetArchetypeEntitiesCount(FloatsArchetype);
	CHECK(OriginalEntityCount == NumEntitiesToCreate);

	FMassExecutionContext Context = EntityManager->CreateExecutionContext(/*DeltaSeconds=*/0.f);
	Query.ParallelForEachEntityChunk(Context, [](FMassExecutionContext& Context)
		{
			Context.Defer().PushCommand<FMassCommandAddTags<FTestFragment_Tag>>(Context.GetEntities());
		}, FMassEntityQuery::EParallelExecutionFlags::Force);

	const int32 OriginalArchetypeCountAfterMove = EntityManager->DebugGetArchetypeEntitiesCount(FloatsArchetype);
	CHECK(OriginalArchetypeCountAfterMove == 0);
	const int32 TargetArchetypeCountAfterMove = EntityManager->DebugGetArchetypeEntitiesCount(TargetArchetype);
	CHECK(OriginalEntityCount == TargetArchetypeCountAfterMove);
}
#endif // WITH_MASSENTITY_DEBUG

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
