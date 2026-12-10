// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "MassArchetypeData.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Mass/Executor.h"
#include "Mass/ProcessingContext.h"
#include "Math/RandomStream.h"
#include "Algo/RandomShuffle.h"
#include "Algo/Compare.h"
#include "Algo/RemoveIf.h"

#include "TestHarness.h"
#include "TestMacros/Assertions.h"

#include <atomic>

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

// Extended fixture that pre-creates 100 entities in FloatsArchetype
struct FChunkCollectionFixture : FMassLLTEntityFixture
{
	TArray<FMassEntityHandle> Entities;

	FChunkCollectionFixture()
	{
		const int32 Count = 100;
		EntityManager->BatchCreateEntities(FloatsArchetype, Count, Entities);
	}
};

TEST_CASE_METHOD(FChunkCollectionFixture, "Mass::ArchetypeEntityCollection::Create::Basic", "[Mass][ArchetypeEntityCollection]")
{
	TArray<FMassEntityHandle> EntitiesSubSet;

	// Should end up as last chunk
	EntitiesSubSet.Add(Entities[99]);
	EntitiesSubSet.Add(Entities[97]);
	EntitiesSubSet.Add(Entities[98]);

	// Should end up as third chunk
	EntitiesSubSet.Add(Entities[20]);
	EntitiesSubSet.Add(Entities[22]);
	EntitiesSubSet.Add(Entities[21]);

	// Should end up as second chunk
	EntitiesSubSet.Add(Entities[18]);

	// Should end up as first chunk
	EntitiesSubSet.Add(Entities[10]);
	EntitiesSubSet.Add(Entities[13]);
	EntitiesSubSet.Add(Entities[11]);
	EntitiesSubSet.Add(Entities[12]);

	FMassArchetypeEntityCollection EntityCollection(FloatsArchetype, EntitiesSubSet, FMassArchetypeEntityCollection::NoDuplicates);
	FMassArchetypeEntityCollection::FConstEntityRangeArrayView Ranges = EntityCollection.GetRanges();
	INFO("The predicted sub-chunk count should match");
	REQUIRE(Ranges.Num() == 4);
	INFO("The [10-13] chunk should be first and start at 10");
	CHECK(Ranges[0].SubchunkStart == 10);
	INFO("The [10-13] chunk should be first and have a length of 4");
	CHECK(Ranges[0].Length == 4);
	INFO("The [18] chunk should be second and start at 18");
	CHECK(Ranges[1].SubchunkStart == 18);
	INFO("The [18] chunk should be second and have a length of 1");
	CHECK(Ranges[1].Length == 1);
	INFO("The [20-22] chunk should be third and start at 20");
	CHECK(Ranges[2].SubchunkStart == 20);
	INFO("The [20-22] chunk should be third and have a length of 3");
	CHECK(Ranges[2].Length == 3);
	INFO("The [97-99] chunk should be fourth and start at 97");
	CHECK(Ranges[3].SubchunkStart == 97);
	INFO("The [97-99] chunk should be fourth and have a length of 3");
	CHECK(Ranges[3].Length == 3);
}

TEST_CASE_METHOD(FChunkCollectionFixture, "Mass::ArchetypeEntityCollection::Create::OrderInvariant", "[Mass][ArchetypeEntityCollection]")
{
	TArray<FMassEntityHandle> EntitiesSubSet(&Entities[10], 30);
	EntitiesSubSet.RemoveAt(10, EAllowShrinking::No);

	FMassArchetypeEntityCollection CollectionFromOrdered(FloatsArchetype, EntitiesSubSet, FMassArchetypeEntityCollection::NoDuplicates);

	FRandomStream Rand(0);
	// Fisher-Yates shuffle using FRandomStream (inlined from MassEntityTestTypes.h)
	for (int32 Index = 0; Index < EntitiesSubSet.Num(); ++Index)
	{
		const int32 NewIndex = Rand.RandRange(0, EntitiesSubSet.Num() - 1);
		EntitiesSubSet.Swap(Index, NewIndex);
	}

	FMassArchetypeEntityCollection CollectionFromRandom(FloatsArchetype, EntitiesSubSet, FMassArchetypeEntityCollection::NoDuplicates);

	INFO("The resulting chunk collection should be the same regardless of the order of input entities");
	CHECK(CollectionFromOrdered.IsSame(CollectionFromRandom));

	// just to roughly make sure the result is what we expect
	FMassArchetypeEntityCollection::FConstEntityRangeArrayView Ranges = CollectionFromOrdered.GetRanges();
	INFO("The result should contain two chunks");
	CHECK(Ranges.Num() == 2);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeEntityCollection::Create::CrossChunk", "[Mass][ArchetypeEntityCollection]")
{
#if WITH_MASSENTITY_DEBUG
	TArray<FMassEntityHandle> Entities;
	const int32 EntitiesPerChunk = EntityManager->DebugGetArchetypeEntitiesCountPerChunk(FloatsArchetype);

	const int32 SpillOver = 10;
	const int32 Count = EntitiesPerChunk + SpillOver;
	EntityManager->BatchCreateEntities(FloatsArchetype, Count, Entities);

	TArray<FMassEntityHandle> EntitiesSubCollection;
	EntitiesSubCollection.Add(Entities[EntitiesPerChunk]);
	for (int32 Index = 1; Index < SpillOver; ++Index)
	{
		EntitiesSubCollection.Add(Entities[EntitiesPerChunk + Index]);
		EntitiesSubCollection.Add(Entities[EntitiesPerChunk - Index]);
	}

	FMassArchetypeEntityCollection EntityCollection(FloatsArchetype, EntitiesSubCollection, FMassArchetypeEntityCollection::NoDuplicates);
	FMassArchetypeEntityCollection::FConstEntityRangeArrayView Ranges = EntityCollection.GetRanges();
	INFO("The given continuous range should get split in two");
	REQUIRE(Ranges.Num() == 2);
	INFO("The part in first archetype's chunk should contain 9 elements");
	CHECK(Ranges[0].Length == 9);
	INFO("The part in second archetype's chunk should contain 10 elements");
	CHECK(Ranges[1].Length == 10);
#endif // WITH_MASSENTITY_DEBUG
}

TEST_CASE_METHOD(FChunkCollectionFixture, "Mass::ArchetypeEntityCollection::Create::TrivialDuplicates", "[Mass][ArchetypeEntityCollection]")
{
	TArray<FMassEntityHandle> EntitiesWithDuplicates;
	EntitiesWithDuplicates.Add(Entities[2]);
	EntitiesWithDuplicates.Add(Entities[2]);

	FMassArchetypeEntityCollection EntityCollection(FloatsArchetype, EntitiesWithDuplicates, FMassArchetypeEntityCollection::FoldDuplicates);
	FMassArchetypeEntityCollection::FConstEntityRangeArrayView Ranges = EntityCollection.GetRanges();
	INFO("The result should have a single subchunk");
	REQUIRE(Ranges.Num() == 1);
	INFO("The resulting subchunk should be of length 1");
	CHECK(Ranges[0].Length == 1);
}

TEST_CASE_METHOD(FChunkCollectionFixture, "Mass::ArchetypeEntityCollection::Create::Duplicates", "[Mass][ArchetypeEntityCollection]")
{
	TArray<FMassEntityHandle> EntitiesWithDuplicates;
	EntitiesWithDuplicates.Add(Entities[0]);
	EntitiesWithDuplicates.Add(Entities[0]);
	EntitiesWithDuplicates.Add(Entities[0]);
	EntitiesWithDuplicates.Add(Entities[1]);
	EntitiesWithDuplicates.Add(Entities[2]);
	EntitiesWithDuplicates.Add(Entities[2]);

	FMassArchetypeEntityCollection EntityCollection(FloatsArchetype, EntitiesWithDuplicates, FMassArchetypeEntityCollection::FoldDuplicates);
	FMassArchetypeEntityCollection::FConstEntityRangeArrayView Ranges = EntityCollection.GetRanges();
	INFO("The result should have a single subchunk");
	REQUIRE(Ranges.Num() == 1);
	INFO("The resulting subchunk should be of length 3");
	CHECK(Ranges[0].Length == 3);
}

TEST_CASE_METHOD(FChunkCollectionFixture, "Mass::ArchetypeEntityCollection::Create::InvalidDuplicates", "[Mass][ArchetypeEntityCollection]")
{
	{
		TArray<FMassEntityHandle> EntitiesSubSet;

		EntitiesSubSet.Add(FMassEntityHandle());
		EntitiesSubSet.Add(Entities[0]);
		EntitiesSubSet.Add(Entities[0]);
		EntitiesSubSet.Add(FMassEntityHandle());

		// The collection constructor logs a LogMass Warning per invalid handle (the graceful handling under test)
		FExpectMassWarnings ExpectedInvalidHandleWarnings;
		FMassArchetypeEntityCollection Collection(FloatsArchetype, EntitiesSubSet, FMassArchetypeEntityCollection::FoldDuplicates);

		INFO("We expect only a single resulting range");
		REQUIRE(Collection.GetRanges().Num() == 1);
		INFO("We expect the range to start at 0");
		CHECK(Collection.GetRanges()[0].SubchunkStart == 0);
		INFO("We expect only a single entity in the resulting range");
		CHECK(Collection.GetRanges()[0].Length == 1);
	}

	{
		TArray<FMassEntityHandle> EntitiesSubSet;

		EntitiesSubSet.Add(Entities[4]);
		EntitiesSubSet.Add(FMassEntityHandle());
		EntitiesSubSet.Add(FMassEntityHandle());
		EntitiesSubSet.Add(Entities[3]);
		EntitiesSubSet.Add(FMassEntityHandle());
		EntitiesSubSet.Add(Entities[1]);

		// The collection constructor logs a LogMass Warning per invalid handle (the graceful handling under test)
		FExpectMassWarnings ExpectedInvalidHandleWarnings;
		FMassArchetypeEntityCollection Collection(FloatsArchetype, EntitiesSubSet, FMassArchetypeEntityCollection::FoldDuplicates);

		INFO("We expect two resulting ranges");
		REQUIRE(Collection.GetRanges().Num() == 2);
		INFO("We expect the first range to consist of a single entity");
		CHECK(Collection.GetRanges()[0].Length == 1);
		INFO("We expect the second range to consist of two entities");
		CHECK(Collection.GetRanges()[1].Length == 2);
	}
}

// The invalid handles are reported by a plain UE_LOGF Warning in CreateEntityRangesWithPayload, not by an
// ensure or a check, so there is nothing for FEnsureScope to absorb and a warning does not fail the run;
// the automation twin's MASS_SCOPED_ENSURE_TEST only pins that log's message and count.
TEST_CASE_METHOD(FChunkCollectionFixture, "Mass::ArchetypeEntityCollection::Create::InvalidDuplicatesWithPayload", "[Mass][ArchetypeEntityCollection]")
{
	REQUIRE(EntityManager);

	TArray<FMassEntityHandle> EntitiesSubSet;
	TArray<FTestFragment_Int> Payload;

	EntitiesSubSet.Add(FMassEntityHandle());
	Payload.Add(FTestFragment_Int(int32(2)));

	EntitiesSubSet.Add(Entities[0]);
	Payload.Add(FTestFragment_Int(int32(0)));

	EntitiesSubSet.Add(Entities[0]);
	Payload.Add(FTestFragment_Int(int32(1)));

	EntitiesSubSet.Add(FMassEntityHandle());
	Payload.Add(FTestFragment_Int(int32(3)));

	// transform typed payload array into generic one for sorting purposes
	FStructArrayView PayloadView(Payload);
	TArray<FMassArchetypeEntityCollectionWithPayload> Result;
	{
		// one Warning per invalid handle is the PASS behaviour here; the automation twin's MASS_SCOPED_ENSURE_TEST
		// registers them, and this clamp is the harness's equivalent
		FExpectMassWarnings ExpectedInvalidHandleWarnings;
		FMassArchetypeEntityCollectionWithPayload::CreateEntityRangesWithPayload(*EntityManager, EntitiesSubSet
			, FMassArchetypeEntityCollection::FoldDuplicates, FMassGenericPayloadView(MakeArrayView(&PayloadView, 1)), Result);
	}

	INFO("We expect only a single result");
	REQUIRE(Result.Num() == 1);
	INFO("We expect only a single resulting range");
	REQUIRE(Result[0].GetEntityCollection().GetRanges().Num() == 1);
	INFO("We expect only a single entity in the resulting range");
	CHECK(Result[0].GetEntityCollection().GetRanges()[0].SubchunkStart == 0);
	CHECK(Result[0].GetEntityCollection().GetRanges()[0].Length == 1);
}

#if WITH_MASSENTITY_DEBUG
// Extended fixture that creates entities spanning 2 chunks
struct FChunkCollectionPayloadFixture : FMassLLTEntityFixture
{
	TArray<FMassEntityHandle> Entities;

	FChunkCollectionPayloadFixture()
	{
		const int32 EntitiesPerChunk = EntityManager->DebugGetArchetypeEntitiesCountPerChunk(FloatsArchetype);
		EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk * 2, Entities);
	}
};

TEST_CASE_METHOD(FChunkCollectionPayloadFixture, "Mass::ArchetypeEntityCollection::Create::TrivialDuplicatesWithPayload", "[Mass][ArchetypeEntityCollection][Debug]")
{
	const int32 EntitiesPerChunk = EntityManager->DebugGetArchetypeEntitiesCountPerChunk(FloatsArchetype);
	TArray<FMassEntityHandle> EntitiesSubSet;
	TArray<FTestFragment_Int> Payload;

	EntitiesSubSet.Add(Entities[EntitiesPerChunk + 20]);
	Payload.Add(FTestFragment_Int(0));
	EntitiesSubSet.Add(Entities[EntitiesPerChunk + 20]);
	Payload.Add(FTestFragment_Int(1));

	FStructArrayView PaloadView(Payload);
	TArray<FMassArchetypeEntityCollectionWithPayload> Result;
	FMassArchetypeEntityCollectionWithPayload::CreateEntityRangesWithPayload(*EntityManager, EntitiesSubSet, FMassArchetypeEntityCollection::FoldDuplicates
		, FMassGenericPayloadView(MakeArrayView(&PaloadView, 1)), Result);

	INFO("We expect only a single result");
	REQUIRE(Result.Num() == 1);
	INFO("We expect only a single resulting range");
	REQUIRE(Result[0].GetEntityCollection().GetRanges().Num() == 1);
	INFO("We expect only a single entity in the resulting range");
	CHECK(Result[0].GetEntityCollection().GetRanges()[0].Length == 1);
}

TEST_CASE_METHOD(FChunkCollectionPayloadFixture, "Mass::ArchetypeEntityCollection::Create::MultiDuplicatesWithPayload", "[Mass][ArchetypeEntityCollection][Debug]")
{
	const int32 EntitiesPerChunk = EntityManager->DebugGetArchetypeEntitiesCountPerChunk(FloatsArchetype);
	TArray<FMassEntityHandle> EntitiesSubSet;
	TArray<FTestFragment_Int> Payload;

	constexpr int32 NumUniques = 3;
	constexpr int32 NumDuplicatesEach = 4;
	int32 FragmentValue = 0;
	for (int32 Iteration = 0; Iteration < NumDuplicatesEach; ++Iteration, ++FragmentValue)
	{
		for (int32 Unique = 0; Unique < NumUniques; ++Unique)
		{
			EntitiesSubSet.Add(Entities[EntitiesPerChunk + 20 + Unique]);
			Payload.Add(FTestFragment_Int(Unique));
		}
	}

	FStructArrayView PaloadView(Payload);
	TArray<FMassArchetypeEntityCollectionWithPayload> Result;
	FMassArchetypeEntityCollectionWithPayload::CreateEntityRangesWithPayload(*EntityManager, EntitiesSubSet, FMassArchetypeEntityCollection::FoldDuplicates
		, FMassGenericPayloadView(MakeArrayView(&PaloadView, 1)), Result);

	INFO("We expect only a single result");
	REQUIRE(Result.Num() == 1);
	INFO("We expect only a single resulting range");
	REQUIRE(Result[0].GetEntityCollection().GetRanges().Num() == 1);
	INFO("We expect exactly NumUniques entities in the resulting range");
	CHECK(Result[0].GetEntityCollection().GetRanges()[0].Length == NumUniques);
	const FMassGenericPayloadViewSlice& PayloadSlice = Result[0].GetPayload();
	for (int32 Unique = 0; Unique < NumUniques; ++Unique)
	{
		INFO("The surviving payload value should match the expected");
		CHECK(PayloadSlice[0].GetAt<FTestFragment_Int>(Unique).Value == Unique);
	}
}

TEST_CASE_METHOD(FChunkCollectionPayloadFixture, "Mass::ArchetypeEntityCollection::Create::WithPayload", "[Mass][ArchetypeEntityCollection][Debug]")
{
	const int32 TotalCount = Entities.Num();
	const int32 SubSetCount = static_cast<int32>(0.6 * Entities.Num());
	TArray<FMassEntityHandle> EntitiesSubSet;
	TArray<FTestFragment_Int> Payload;

	TArray<int32> Indices;
	Indices.AddUninitialized(TotalCount);
	for (int32 Index = 0; Index < Indices.Num(); ++Index)
	{
		Indices[Index] = Index;
	}

	FMath::SRandInit(TotalCount);
	Algo::RandomShuffle(Indices);
	Indices.SetNum(SubSetCount);

	for (int32 i : Indices)
	{
		EntitiesSubSet.Add(Entities[i]);
		Payload.Add(FTestFragment_Int(i));
	}

	FStructArrayView PaloadView(Payload);
	TArray<FMassArchetypeEntityCollectionWithPayload> Result;
	FMassArchetypeEntityCollectionWithPayload::CreateEntityRangesWithPayload(*EntityManager, EntitiesSubSet, FMassArchetypeEntityCollection::FoldDuplicates
		, FMassGenericPayloadView(MakeArrayView(&PaloadView, 1)), Result);

	// at this point Payload should be sorted ascending
	for (int32 Index = 1; Index < Payload.Num(); ++Index)
	{
		INFO("Items in Payload should be arranged in an ascending manner");
		CHECK(Payload[Index].Value >= Payload[Index-1].Value);
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::ZeroLengthRanges::Destroy", "[Mass][ArchetypeEntityCollection][Debug]")
{
	REQUIRE(EntityManager);
	const FMassArchetypeHandle SourceArchetype = FloatsArchetype;
	const int32 EntitiesPerChunk = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(SourceArchetype).GetNumEntitiesPerChunk();
	const int32 NumChunks = 3;
	const int32 EntityCount = NumChunks * EntitiesPerChunk;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(SourceArchetype, {}, EntityCount, Entities);

	INFO("Entity creation generated expected number of entities");
	CHECK(EntityCount == FMassArchetypeHelper::ArchetypeDataFromHandleChecked(SourceArchetype).GetNumEntities());

	FMassEntityQuery Query(EntityManager);
	Query.CacheArchetypes();
	FMassArchetypeEntityCollection Collection(SourceArchetype);
	INFO("Created collection has expected number of ranges");
	CHECK(Collection.GetRanges().Num() == NumChunks);

	EntityManager->BatchDestroyEntityChunks(Collection);
	INFO("Entity destruction destroyed all entities");
	CHECK(FMassArchetypeHelper::ArchetypeDataFromHandleChecked(SourceArchetype).GetNumEntities() == 0);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::ZeroLengthRanges::Execute", "[Mass][ArchetypeEntityCollection][Debug]")
{
	REQUIRE(EntityManager);
	const FMassArchetypeHandle SourceArchetype = FloatsArchetype;
	const int32 EntitiesPerChunk = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(SourceArchetype).GetNumEntitiesPerChunk();
	const int32 NumChunks = 3;
	const int32 EntityCount = NumChunks * EntitiesPerChunk;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(SourceArchetype, {}, EntityCount, Entities);
	FMassArchetypeEntityCollection Collection(SourceArchetype);

	INFO("Entity creation generated expected number of entities");
	CHECK(EntityCount == FMassArchetypeHelper::ArchetypeDataFromHandleChecked(SourceArchetype).GetNumEntities());

	int32 ProcessedEntitiesCount = 0;
	UMassLLTProcessorBase* Processor = NewTestProcessor<UMassLLTProcessorBase>(EntityManager);
	Processor->ForEachEntityChunkExecutionFunction = [&ProcessedEntitiesCount](FMassExecutionContext& Context)
	{
		ProcessedEntitiesCount += Context.GetNumEntities();
	};
	Processor->EntityQuery.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);

	FMassProcessingContext ProcessingContext(EntityManager, /*DeltaSeconds=*/0.f);
	UE::Mass::Executor::RunProcessorsView(MakeArrayView((UMassProcessor**)&Processor, 1), ProcessingContext, MakeConstArrayView(&Collection, 1));

	INFO("Number of entities processed matches expectations");
	CHECK(ProcessedEntitiesCount == EntityCount);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::ZeroLengthRanges::BatchMove", "[Mass][ArchetypeEntityCollection][Debug]")
{
	REQUIRE(EntityManager);
	const FMassArchetypeHandle SourceArchetype = FloatsArchetype;
	const int32 EntitiesPerChunk = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(SourceArchetype).GetNumEntitiesPerChunk();
	const int32 NumChunks = 3;
	const int32 EntityCount = NumChunks * EntitiesPerChunk;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(SourceArchetype, {}, EntityCount, Entities);
	FMassArchetypeEntityCollection Collection(SourceArchetype);

	const UScriptStruct* AddedTag = FTestTag_A::StaticStruct();

	INFO("Entity creation generated expected number of entities");
	CHECK(EntityCount == FMassArchetypeHelper::ArchetypeDataFromHandleChecked(SourceArchetype).GetNumEntities());
	CHECK(EntityCount == Entities.Num());

	EntityManager->BatchChangeTagsForEntities(MakeArrayView(&Collection, 1), FMassTagBitSet(AddedTag), {});

	const FMassArchetypeHandle NewArchetype = EntityManager->GetArchetypeForEntity(Entities[0]);
	INFO("Entities have changed their host archetype");
	CHECK_FALSE(NewArchetype == SourceArchetype);

	const FMassArchetypeHandle ExpectedArchetype = EntityManager->CreateArchetype(SourceArchetype, MakeArrayView(&AddedTag, 1));
	INFO("The new archetype matches expectations");
	CHECK(NewArchetype == ExpectedArchetype);
	INFO("All the entities have been moved to the expected archetype");
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(NewArchetype) == EntityCount);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::ZeroLengthRanges::BatchSetFragmentValues", "[Mass][ArchetypeEntityCollection][Debug]")
{
	REQUIRE(EntityManager);
	const FMassArchetypeHandle SourceArchetype = FloatsArchetype;
	const int32 EntitiesPerChunk = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(SourceArchetype).GetNumEntitiesPerChunk();
	const int32 NumChunks = 3;
	const int32 EntityCount = NumChunks * EntitiesPerChunk;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(SourceArchetype, {}, EntityCount, Entities);

	INFO("Entity creation generated expected number of entities");
	CHECK(EntityCount == FMassArchetypeHelper::ArchetypeDataFromHandleChecked(SourceArchetype).GetNumEntities());
	CHECK(EntityCount == Entities.Num());

	FMassArchetypeEntityCollectionWithPayload EntityCollectionWithEmptyPayload{FMassArchetypeEntityCollection(SourceArchetype)};

	const FMassFragmentBitSet AddedFragmentsBitSet(FTestFragment_Int::StaticStruct());
	EntityManager->BatchAddFragmentInstancesForEntities(MakeArrayView(&EntityCollectionWithEmptyPayload, 1), AddedFragmentsBitSet);

	const FMassArchetypeHandle NewArchetype = EntityManager->GetArchetypeForEntity(Entities[0]);
	INFO("Entities have changed their host archetype");
	CHECK_FALSE(NewArchetype == SourceArchetype);

	const FMassArchetypeHandle ExpectedArchetype = FloatsIntsArchetype;
	INFO("The new archetype matches expectations");
	CHECK(NewArchetype == ExpectedArchetype);
	INFO("All the entities have been moved to the expected archetype");
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(NewArchetype) == EntityCount);
}

// Fills three chunks of FloatsArchetype, then empties the middle one. Only trailing empty chunks get
// removed from an archetype and an empty chunk's memory is released, so a whole-archetype collection
// built afterwards contains a zero-length range over a chunk whose entity array is not allocated.
struct FEmptyMiddleChunkFixture : FMassLLTEntityFixture
{
	static constexpr int32 NumChunks = 3;
	TArray<FMassEntityHandle> Entities;
	int32 EntitiesPerChunk = 0;

	FEmptyMiddleChunkFixture()
	{
		EntitiesPerChunk = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype).GetNumEntitiesPerChunk();
		EntityManager->BatchCreateEntities(FloatsArchetype, {}, NumChunks * EntitiesPerChunk, Entities);
		EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData() + EntitiesPerChunk, EntitiesPerChunk));
		Entities.RemoveAt(EntitiesPerChunk, EntitiesPerChunk, EAllowShrinking::No);
	}
};

// Regression guard rather than a reproduction: before BatchDestroyEntityChunks validated resolved range
// lengths, the empty-chunk range formed a pointer into the freed entity array but never read through it,
// so this scenario passed by accident. The guard pins the now deliberate skip.
TEST_CASE_METHOD(FEmptyMiddleChunkFixture, "Mass::Entity::ZeroLengthRanges::EmptyMiddleChunk::Destroy", "[Mass][ArchetypeEntityCollection][Debug]")
{
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	INFO("Emptying the middle chunk keeps the chunk count intact");
	REQUIRE(ArchetypeData.GetChunkCount() == NumChunks);

	FMassArchetypeEntityCollection Collection(FloatsArchetype);
	INFO("Whole-archetype collection covers every chunk, the empty one included");
	REQUIRE(Collection.GetRanges().Num() == NumChunks);

	EntityManager->BatchDestroyEntityChunks(Collection);
	INFO("All remaining entities got destroyed");
	CHECK(ArchetypeData.GetNumEntities() == 0);
	for (const FMassEntityHandle& Entity : Entities)
	{
		CHECK_FALSE(EntityManager->IsEntityValid(Entity));
	}
}

// Refactor-equivalence coverage: BatchMoveEntitiesToAnotherArchetype already skipped empty-chunk ranges
// before the validation got factored into the shared helper.
TEST_CASE_METHOD(FEmptyMiddleChunkFixture, "Mass::Entity::ZeroLengthRanges::EmptyMiddleChunk::BatchMove", "[Mass][ArchetypeEntityCollection][Debug]")
{
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	INFO("Emptying the middle chunk keeps the chunk count intact");
	REQUIRE(ArchetypeData.GetChunkCount() == NumChunks);

	FMassArchetypeEntityCollection Collection(FloatsArchetype);
	INFO("Whole-archetype collection covers every chunk, the empty one included");
	REQUIRE(Collection.GetRanges().Num() == NumChunks);

	const UScriptStruct* AddedTag = FTestTag_A::StaticStruct();
	EntityManager->BatchChangeTagsForEntities(MakeArrayView(&Collection, 1), FMassTagBitSet(AddedTag), {});

	const FMassArchetypeHandle NewArchetype = EntityManager->GetArchetypeForEntity(Entities[0]);
	INFO("Entities have changed their host archetype");
	CHECK_FALSE(NewArchetype == FloatsArchetype);
	INFO("All remaining entities have been moved to the new archetype");
	CHECK(EntityManager->DebugGetArchetypeEntitiesCount(NewArchetype) == Entities.Num());
	INFO("The source archetype is left empty");
	CHECK(ArchetypeData.GetNumEntities() == 0);
}

// Covers the sparse-element batch loops, which dereference the chunk's entity array for non-tag element
// types and are guarded against empty chunks only by the resolved-length skip.
TEST_CASE_METHOD(FEmptyMiddleChunkFixture, "Mass::Entity::ZeroLengthRanges::EmptyMiddleChunk::SparseAddRemove"
	, "[Mass][ArchetypeEntityCollection][Debug]")
{
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	INFO("Emptying the middle chunk keeps the chunk count intact");
	REQUIRE(ArchetypeData.GetChunkCount() == NumChunks);

	FMassArchetypeEntityCollection Collection(FloatsArchetype);
	INFO("Whole-archetype collection covers every chunk, the empty one included");
	REQUIRE(Collection.GetRanges().Num() == NumChunks);

	const UScriptStruct* SparseType = FTestFragment_SparseInt::StaticStruct();
	ArchetypeData.BatchAddSparseElementToEntities(Collection, SparseType);
	INFO("Entities got the sparse element");
	CHECK(ArchetypeData.HasSparseElementForEntity(SparseType, Entities[0]));
	CHECK(ArchetypeData.HasSparseElementForEntity(SparseType, Entities.Last()));

	ArchetypeData.BatchRemoveSparseElementFromEntities(Collection, SparseType);
	INFO("Entities lost the sparse element");
	CHECK_FALSE(ArchetypeData.HasSparseElementForEntity(SparseType, Entities[0]));
	CHECK_FALSE(ArchetypeData.HasSparseElementForEntity(SparseType, Entities.Last()));
}

// Regression guard rather than a reproduction, same as EmptyMiddleChunk::Destroy: the empty chunk's range
// resolves to zero entities, and emptying a chunk frees its RawMemory, so pre-guard the export formed
// nullptr + EntityListOffsetWithinChunk and memcpy'd zero bytes from it - UB that no build configuration
// would have caught. The guard pins the deliberate skip.
TEST_CASE_METHOD(FEmptyMiddleChunkFixture, "Mass::Entity::ZeroLengthRanges::EmptyMiddleChunk::ExportHandles"
	, "[Mass][ArchetypeEntityCollection][Debug]")
{
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	INFO("Emptying the middle chunk keeps the chunk count intact");
	REQUIRE(ArchetypeData.GetChunkCount() == NumChunks);

	FMassArchetypeEntityCollection Collection(FloatsArchetype);
	INFO("Whole-archetype collection covers every chunk, the empty one included");
	REQUIRE(Collection.GetRanges().Num() == NumChunks);

	TArray<FMassEntityHandle> ExportedHandles;
	INFO("The export reports it produced handles");
	CHECK(Collection.ExportEntityHandles(ExportedHandles));
	INFO("The empty chunk contributes nothing and the populated ones export in order");
	CHECK(Algo::Compare(ExportedHandles, Entities));
}

// Drives a payload-consuming batch operation into an invalid range: destroying a trailing chunk's entities
// removes the chunk itself, so a collection built beforehand keeps a range referring to a chunk index that
// no longer exists. The batch must apply the ranges preceding the invalid one, then abort and report it.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::ZeroLengthRanges::StaleRange::PayloadAbort", "[Mass][ArchetypeEntityCollection][Debug]")
{
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
	const int32 EntityCount = 2 * EntitiesPerChunk;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, {}, EntityCount, Entities);

	FMassArchetypeEntityCollection Collection(FloatsArchetype);
	INFO("Whole-archetype collection covers both chunks");
	REQUIRE(Collection.GetRanges().Num() == 2);

	EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData() + EntitiesPerChunk, EntitiesPerChunk));
	INFO("Emptied trailing chunk got trimmed");
	REQUIRE(ArchetypeData.GetChunkCount() == 1);

	const UScriptStruct* SparseType = FTestFragment_SparseInt::StaticStruct();
	constexpr int32 PayloadValue = 7;
	TArray<FTestFragment_SparseInt> Payload;
	Payload.Init(FTestFragment_SparseInt(PayloadValue), EntityCount);

	bool bApplied = true;
	{
		// the abort is reported through testableEnsureAlwaysMsgf in TryResolveRangeLength, on this thread
		FEnsureScope ExpectedStaleRangeEnsure;
		bApplied = ArchetypeData.BatchAddSparseElementToEntities(Collection, SparseType, FStructArrayView(Payload));
	}
	INFO("The batch reports it got aborted on the invalid range");
	CHECK_FALSE(bApplied);
	INFO("Ranges preceding the invalid one still got their payload applied");
	CHECK(ArchetypeData.HasSparseElementForEntity(SparseType, Entities[0]));
}

// BatchSetFragmentValues refuses a collection containing a stale range before writing anything: unlike the
// sparse batch (PayloadAbort above), payload-to-entity correspondence spans the whole batch, so ranges
// preceding the invalid one must not receive values either.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::ZeroLengthRanges::StaleRange::BatchSetRefusal", "[Mass][ArchetypeEntityCollection][Debug]")
{
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
	const int32 EntityCount = 2 * EntitiesPerChunk;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, {}, EntityCount, Entities);

	FMassArchetypeEntityCollection Collection(FloatsArchetype);
	INFO("Whole-archetype collection covers both chunks");
	REQUIRE(Collection.GetRanges().Num() == 2);

	EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData() + EntitiesPerChunk, EntitiesPerChunk));
	INFO("Emptied trailing chunk got trimmed");
	REQUIRE(ArchetypeData.GetChunkCount() == 1);

	TArray<FTestFragment_Float> Payload;
	Payload.Init(FTestFragment_Float(7.f), EntityCount);
	FStructArrayView PayloadView(Payload);
	const FMassGenericPayloadView GenericPayload(MakeArrayView(&PayloadView, 1));

	bool bApplied = true;
	{
		// the expected refusal drives a production Error log; clamp it so log severity alone cannot flip
		// the step (the AITEST twin pins the message and count; this harness only has verbosity clamps)
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogMass, ELogVerbosity::Fatal);
		// the refusal itself is a testableEnsureAlwaysMsgf raised on this thread, so FEnsureScope absorbs it
		FEnsureScope ExpectedRefusalEnsure;
		bApplied = ArchetypeData.BatchSetFragmentValues(Collection.GetRanges()
			, FMassGenericPayloadViewSlice(GenericPayload, 0, Payload.Num()));
	}
	INFO("The batch reports refusal");
	CHECK_FALSE(bApplied);
	INFO("No partial writes: the surviving chunk kept its values");
	CHECK(EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entities[0]).Value == 0.f);
	CHECK(EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entities[EntitiesPerChunk - 1]).Value == 0.f);
}

// A Length==0-encoded range over a chunk that shrank resolves successfully to a shorter length, so no range
// is ever invalid; only the resolved total betrays that the payload no longer corresponds to the entities.
// BatchSetFragmentValues must refuse on that total before writing anything.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::ZeroLengthRanges::ShrunkChunk::BatchSetRefusal", "[Mass][ArchetypeEntityCollection][Debug]")
{
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
	INFO("Test needs chunks holding at least two entities so the shrink below destroys something");
	REQUIRE(EntitiesPerChunk >= 2);
	const int32 EntityCount = 2 * EntitiesPerChunk;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, {}, EntityCount, Entities);

	FMassArchetypeEntityCollection Collection(FloatsArchetype);
	INFO("Whole-archetype collection covers both chunks");
	REQUIRE(Collection.GetRanges().Num() == 2);

	// shrink the first chunk after the collection (and a payload matching it) got built
	EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData(), EntitiesPerChunk / 2));

	TArray<FTestFragment_Float> Payload;
	Payload.Init(FTestFragment_Float(7.f), EntityCount);
	FStructArrayView PayloadView(Payload);
	const FMassGenericPayloadView GenericPayload(MakeArrayView(&PayloadView, 1));

	bool bApplied = true;
	{
		// the expected refusal drives a production Error log; clamp it so log severity alone cannot flip
		// the step (the AITEST twin pins the message and count; this harness only has verbosity clamps)
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogMass, ELogVerbosity::Fatal);
		// the refusal itself is a testableEnsureAlwaysMsgf raised on this thread, so FEnsureScope absorbs it
		FEnsureScope ExpectedRefusalEnsure;
		bApplied = ArchetypeData.BatchSetFragmentValues(Collection.GetRanges()
			, FMassGenericPayloadViewSlice(GenericPayload, 0, Payload.Num()));
	}
	INFO("The batch reports refusal");
	CHECK_FALSE(bApplied);
	INFO("No partial writes: the shrunk chunk's surviving entities kept their values");
	CHECK(EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entities[EntitiesPerChunk - 1]).Value == 0.f);
	INFO("No partial writes: the second chunk's entities kept their values");
	CHECK(EntityManager->GetFragmentDataChecked<FTestFragment_Float>(Entities[EntitiesPerChunk]).Value == 0.f);
}

// Covers ExportEntityHandles' rejection of a stale range, which resolves to INDEX_NONE rather than to a
// length spanning a chunk that is gone.
// Goes at the archetype directly because FMassArchetypeEntityCollection::ExportEntityHandles gates on
// IsUpToDate() first, and every removal path bumps EntityOrderVersion, so a stale range implies that gate
// fails: it is a check() that would take the process down before the guard is reached. The guard's live
// audience is Shipping, where DO_CHECK strips that gate and the range would otherwise be read out of bounds.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::ZeroLengthRanges::StaleRange::ExportHandles", "[Mass][ArchetypeEntityCollection][Debug]")
{
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, {}, 2 * EntitiesPerChunk, Entities);

	FMassArchetypeEntityCollection Collection(FloatsArchetype);
	INFO("Whole-archetype collection covers both chunks");
	REQUIRE(Collection.GetRanges().Num() == 2);

	EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData() + EntitiesPerChunk, EntitiesPerChunk));
	Entities.SetNum(EntitiesPerChunk, EAllowShrinking::No);
	INFO("Emptied trailing chunk got trimmed");
	REQUIRE(ArchetypeData.GetChunkCount() == 1);

	TArray<FMassEntityHandle> ExportedHandles;
	{
		// TryResolveRangeLength reports the stale range through testableEnsureAlwaysMsgf and recovers on the
		// return value, so the skip happens without the automation suite's TestsInProgress counter. The scope
		// only absorbs the ensure; the behaviour below is what is asserted.
		FEnsureScope EnsureScope;
		ArchetypeData.ExportEntityHandles(Collection.GetRanges(), ExportedHandles);
	}

	INFO("The surviving chunk's range still exported, the stale one contributed nothing");
	CHECK(Algo::Compare(ExportedHandles, Entities));
}

// Covers the stale-range guard in ExecutionFunctionForChunk, which is the per-range entry point the parallel
// path uses; ParallelExecutionFlags::Force keeps the call off the serial fallback. Before the guard the stale
// range indexed Chunks directly.
//
// DISABLED in LLT: the guard reports through testableEnsureAlwaysMsgf in FMassArchetypeData::TryResolveRangeLength,
// reached from FMassArchetypeData::ExecuteFunction on a task-graph worker. FEnsureScope installs its handler in a
// thread_local (Core/Private/Misc/AssertionMacros.cpp:497), ParallelForEachEntityChunk queues one job per range
// (MassCore/Private/EntityQuery.cpp) and exposes no per-job setup hook, and which worker takes the stale range is
// the scheduler's choice - so no absorber placed in test code can sit on the raising thread. This stays covered by
// the automation suite.
DISABLED_TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::ZeroLengthRanges::StaleRange::ParallelExecute", "[Mass][ArchetypeEntityCollection][Debug]")
{
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, {}, 2 * EntitiesPerChunk, Entities);

	FMassArchetypeEntityCollection Collection(FloatsArchetype);
	INFO("Whole-archetype collection covers both chunks");
	REQUIRE(Collection.GetRanges().Num() == 2);

	EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData() + EntitiesPerChunk, EntitiesPerChunk));
	INFO("Emptied trailing chunk got trimmed");
	REQUIRE(ArchetypeData.GetChunkCount() == 1);

	FMassEntityQuery Query(EntityManager);
	Query.AddRequirement<FTestFragment_Float>(EMassFragmentAccess::ReadOnly);

	std::atomic<int32> ProcessedEntitiesCount = 0;
	FMassExecutionContext Context = EntityManager->CreateExecutionContext(/*DeltaSeconds=*/0.f);
	// lvalue on purpose: the rvalue overload asserts the collection is up to date, which is exactly what it is not
	Context.SetEntityCollection(Collection);

	Query.ParallelForEachEntityChunk(Context, [&ProcessedEntitiesCount](FMassExecutionContext& Context)
		{
			ProcessedEntitiesCount += Context.GetNumEntities();
		}, FMassEntityQuery::EParallelExecutionFlags::Force);

	INFO("Only the surviving chunk's entities got processed");
	CHECK(ProcessedEntitiesCount.load() == EntitiesPerChunk);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ArchetypeEntityCollection::ExportHandles::CreatedEntities", "[Mass][ArchetypeEntityCollection][Debug]")
{
	REQUIRE(EntityManager);
	const FMassArchetypeHandle SourceArchetype = FloatsArchetype;
	const int32 EntitiesPerChunk = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(SourceArchetype).GetNumEntitiesPerChunk();
	const int32 NumChunks = 3;
	const int32 EntityCount = NumChunks * EntitiesPerChunk;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(SourceArchetype, {}, EntityCount, Entities);

	// deterministically removing half of the entities
	FRandomStream RandomStream(0);
	const int32 RemainingCount = Algo::StableRemoveIf(Entities, [&RandomStream](const FMassEntityHandle& Element)
	{
		return RandomStream.FRand() < 0.5f;
	});
	Entities.SetNum(RemainingCount);

	FMassArchetypeEntityCollection Collection(SourceArchetype, Entities, FMassArchetypeEntityCollection::EDuplicatesHandling::NoDuplicates);

	TArray<FMassEntityHandle> ExportedHandles;
	Collection.ExportEntityHandles(ExportedHandles);

	INFO("Exported handles are the same as the input data");
	CHECK(Algo::Compare(ExportedHandles, Entities));
}

#endif // WITH_MASSENTITY_DEBUG

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
