// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTTypes.h"
#include "MassArchetypeData.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/EntityManager.h"
#include "Algo/Count.h"

#include "TestHarness.h"
#include "TestMacros/Assertions.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

// Space freed in a leading chunk is reused by the next single-entity add instead of growing the chunk array.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ChunkSpaceHint::SingleAddReuse", "[Mass][ChunkSpaceHint]")
{
	REQUIRE(EntityManager);

	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk * 3, Entities);
	INFO("Setup: three exactly-full chunks");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	EntityManager->DestroyEntity(Entities[0]);
	INFO("Freeing one slot in chunk 0 keeps the chunk count");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	const FMassEntityHandle NewEntity = EntityManager->CreateEntity(FloatsArchetype);
	INFO("Added entity is valid");
	CHECK(EntityManager->IsEntityValid(NewEntity));
	INFO("The add reuses the freed slot instead of growing the chunk array");
	CHECK(ArchetypeData.GetChunkCount() == 3);
	INFO("Entity count is back to the original");
	CHECK(ArchetypeData.GetNumEntities() == EntitiesPerChunk * 3);
}

// A chunk emptied by one shared-values group gets recycled by an add of a different group: emptying must pull
// every group's hint down, not just the emptied chunk's own.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ChunkSpaceHint::CrossGroupRecycle", "[Mass][ChunkSpaceHint]")
{
	REQUIRE(EntityManager);

	FMassArchetypeSharedFragmentValues SharedValuesA;
	SharedValuesA.Add(FSharedStruct::Make<FTestSharedFragment_Int>(10));
	SharedValuesA.Sort();
	FMassArchetypeSharedFragmentValues SharedValuesB;
	SharedValuesB.Add(FSharedStruct::Make<FTestSharedFragment_Int>(20));
	SharedValuesB.Sort();

	const FMassEntityHandle FirstA = EntityManager->CreateEntity(FloatsArchetype, SharedValuesA);
	const FMassArchetypeHandle Archetype = EntityManager->GetArchetypeForEntity(FirstA);
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(Archetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();

	TArray<FMassEntityHandle> EntitiesA;
	EntitiesA.Add(FirstA);
	EntityManager->BatchCreateEntities(Archetype, SharedValuesA, EntitiesPerChunk * 2 - 1, EntitiesA);
	// Fill one chunk with B one entity at a time: only GetOrAddChunk advances per-hash entries, so a
	// batch create would leave B's entry at 0 and the emptied-chunk sweep below would go unobserved.
	TArray<FMassEntityHandle> EntitiesB;
	EntitiesB.Reserve(EntitiesPerChunk);
	for (int32 Index = 0; Index < EntitiesPerChunk; ++Index)
	{
		EntitiesB.Add(EntityManager->CreateEntity(FloatsArchetype, SharedValuesB));
	}
	INFO("Setup: two full A chunks plus one full B chunk");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	// Empty A's first chunk. It is not trailing, so the chunk stays in the array, empty.
	EntityManager->BatchDestroyEntities(MakeArrayView(EntitiesA.GetData(), EntitiesPerChunk));
	INFO("Emptied leading chunk stays in the array");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	const FMassEntityHandle NewB = EntityManager->CreateEntity(FloatsArchetype, SharedValuesB);
	INFO("New B entity lands in the same archetype");
	CHECK(EntityManager->GetArchetypeForEntity(NewB) == Archetype);
	INFO("B recycles the chunk A emptied instead of appending a new one");
	CHECK(ArchetypeData.GetChunkCount() == 3);
	const FTestSharedFragment_Int* NewBValues = EntityManager->GetSharedFragmentDataPtr<FTestSharedFragment_Int>(NewB);
	INFO("Recycled placement carries shared fragment values");
	REQUIRE(NewBValues != nullptr);
	INFO("Recycled placement carries B's values");
	CHECK(NewBValues->Value == 20);
}

// A partial chunk belonging to another shared-values group neither receives foreign entities nor blocks them:
// adds of the first group skip it and land in their own group's space.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ChunkSpaceHint::ForeignPartialChunkSkipped", "[Mass][ChunkSpaceHint]")
{
	REQUIRE(EntityManager);

	FMassArchetypeSharedFragmentValues SharedValuesA;
	SharedValuesA.Add(FSharedStruct::Make<FTestSharedFragment_Int>(10));
	SharedValuesA.Sort();
	FMassArchetypeSharedFragmentValues SharedValuesB;
	SharedValuesB.Add(FSharedStruct::Make<FTestSharedFragment_Int>(20));
	SharedValuesB.Sort();

	const FMassEntityHandle FirstA = EntityManager->CreateEntity(FloatsArchetype, SharedValuesA);
	const FMassArchetypeHandle Archetype = EntityManager->GetArchetypeForEntity(FirstA);
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(Archetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();

	// Chunk 0: full A. Chunk 1: partial B, sitting in the middle of A's space.
	TArray<FMassEntityHandle> Scratch;
	Scratch.Add(FirstA);
	EntityManager->BatchCreateEntities(Archetype, SharedValuesA, EntitiesPerChunk - 1, Scratch);
	const FMassEntityHandle LoneB = EntityManager->CreateEntity(FloatsArchetype, SharedValuesB);
	INFO("B entity lands in the same archetype");
	CHECK(EntityManager->GetArchetypeForEntity(LoneB) == Archetype);
	INFO("Setup: full A chunk plus partial B chunk");
	CHECK(ArchetypeData.GetChunkCount() == 2);

	// A whole chunk's worth of A adds, one by one: each must skip B's partial chunk.
	FMassEntityHandle LastA;
	for (int32 Index = 0; Index < EntitiesPerChunk; ++Index)
	{
		LastA = EntityManager->CreateEntity(FloatsArchetype, SharedValuesA);
	}
	INFO("A's adds fill exactly one new chunk, skipping B's partial one");
	CHECK(ArchetypeData.GetChunkCount() == 3);
	const FTestSharedFragment_Int* LastAValues = EntityManager->GetSharedFragmentDataPtr<FTestSharedFragment_Int>(LastA);
	INFO("Added A entity resolves its shared fragment");
	REQUIRE(LastAValues != nullptr);
	INFO("A's adds did not land in B's chunk");
	CHECK(LastAValues->Value == 10);
}

// The batch add path reuses a chunk emptied mid-array instead of growing the chunk array.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ChunkSpaceHint::BatchReuse", "[Mass][ChunkSpaceHint]")
{
	REQUIRE(EntityManager);

	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk * 3, Entities);
	INFO("Setup: three exactly-full chunks");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	// Empty the middle chunk; it is not trailing, so it stays in the array.
	EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData() + EntitiesPerChunk, EntitiesPerChunk));
	INFO("Emptied middle chunk stays in the array");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	TArray<FMassEntityHandle> Refill;
	EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk, Refill);
	INFO("Batch add refills the emptied chunk instead of growing the array");
	CHECK(ArchetypeData.GetChunkCount() == 3);
	INFO("Entity count is back to the original");
	CHECK(ArchetypeData.GetNumEntities() == EntitiesPerChunk * 3);
}

// The batch add path recycles a chunk emptied by a DIFFERENT shared-values group instead of appending a new
// chunk, mirroring the single-entity path: an empty chunk's stale values must not gate batch placement.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ChunkSpaceHint::BatchCrossGroupRecycle", "[Mass][ChunkSpaceHint]")
{
	REQUIRE(EntityManager);

	FMassArchetypeSharedFragmentValues SharedValuesA;
	SharedValuesA.Add(FSharedStruct::Make<FTestSharedFragment_Int>(10));
	SharedValuesA.Sort();
	FMassArchetypeSharedFragmentValues SharedValuesB;
	SharedValuesB.Add(FSharedStruct::Make<FTestSharedFragment_Int>(20));
	SharedValuesB.Sort();

	const FMassEntityHandle FirstA = EntityManager->CreateEntity(FloatsArchetype, SharedValuesA);
	const FMassArchetypeHandle Archetype = EntityManager->GetArchetypeForEntity(FirstA);
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(Archetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();

	TArray<FMassEntityHandle> EntitiesA;
	EntitiesA.Add(FirstA);
	EntityManager->BatchCreateEntities(Archetype, SharedValuesA, EntitiesPerChunk * 2 - 1, EntitiesA);
	TArray<FMassEntityHandle> EntitiesB;
	EntityManager->BatchCreateEntities(Archetype, SharedValuesB, EntitiesPerChunk, EntitiesB);
	INFO("Setup: two full A chunks plus one full B chunk");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	// Empty A's first chunk. It is not trailing, so it stays in the array, empty, still carrying A's values.
	EntityManager->BatchDestroyEntities(MakeArrayView(EntitiesA.GetData(), EntitiesPerChunk));
	INFO("Emptied leading chunk stays in the array");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	TArray<FMassEntityHandle> NewB;
	EntityManager->BatchCreateEntities(Archetype, SharedValuesB, EntitiesPerChunk, NewB);
	INFO("The batch produced entities to inspect");
	REQUIRE(NewB.Num() > 0);
	INFO("New B entities land in the same archetype");
	CHECK(EntityManager->GetArchetypeForEntity(NewB[0]) == Archetype);
	INFO("The batch recycles the chunk A emptied instead of appending a new one");
	CHECK(ArchetypeData.GetChunkCount() == 3);
	// with the other two chunks full, all three being non-empty pins the batch to the recycled chunk
	INFO("No chunk is left empty after the recycle");
	CHECK(ArchetypeData.GetNonEmptyChunkCount() == 3);
	const FTestSharedFragment_Int* NewBValues = EntityManager->GetSharedFragmentDataPtr<FTestSharedFragment_Int>(NewB[0]);
	INFO("Recycled placement carries shared fragment values");
	REQUIRE(NewBValues != nullptr);
	INFO("Recycled placement carries B's values");
	CHECK(NewBValues->Value == 20);
}

// Compaction empties a chunk without going through the entity-removal paths; a later add of a DIFFERENT
// shared-values group must still find the space it freed, which requires compaction to pull every group's
// hint entry down, not just the emptied chunk's own.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ChunkSpaceHint::CompactionRecycle", "[Mass][ChunkSpaceHint]")
{
	REQUIRE(EntityManager);

	FMassArchetypeSharedFragmentValues SharedValuesA;
	SharedValuesA.Add(FSharedStruct::Make<FTestSharedFragment_Int>(10));
	SharedValuesA.Sort();
	FMassArchetypeSharedFragmentValues SharedValuesB;
	SharedValuesB.Add(FSharedStruct::Make<FTestSharedFragment_Int>(20));
	SharedValuesB.Sort();

	const FMassEntityHandle FirstA = EntityManager->CreateEntity(FloatsArchetype, SharedValuesA);
	const FMassArchetypeHandle Archetype = EntityManager->GetArchetypeForEntity(FirstA);
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(Archetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
	INFO("Test needs chunks holding at least four entities");
	CHECK(EntitiesPerChunk >= 4);

	TArray<FMassEntityHandle> EntitiesA;
	EntitiesA.Add(FirstA);
	EntityManager->BatchCreateEntities(Archetype, SharedValuesA, EntitiesPerChunk * 2 - 1, EntitiesA);
	INFO("Setup: two exactly-full A chunks");
	CHECK(ArchetypeData.GetChunkCount() == 2);

	// Make chunk 0 a quarter full and chunk 1 three-quarters full: both partial, so both become
	// compaction candidates, and compaction drains the fullest partial into the emptiest one.
	const int32 Quarter = EntitiesPerChunk / 4;
	EntityManager->BatchDestroyEntities(MakeArrayView(EntitiesA.GetData(), EntitiesPerChunk - Quarter));
	EntityManager->BatchDestroyEntities(MakeArrayView(EntitiesA.GetData() + EntitiesPerChunk, Quarter));

	// Fill one B chunk one entity at a time, so B's per-hash entry advances past A's partial chunks
	// (only GetOrAddChunk advances per-hash entries).
	for (int32 Index = 0; Index < EntitiesPerChunk; ++Index)
	{
		EntityManager->CreateEntity(FloatsArchetype, SharedValuesB);
	}
	INFO("Setup: two partial A chunks plus one full B chunk");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	const int32 NumEntitiesBeforeCompaction = ArchetypeData.GetNumEntities();
	EntityManager->DoEntityCompaction(TNumericLimits<double>::Max());
	INFO("Compaction moves entities without destroying any");
	CHECK(ArchetypeData.GetNumEntities() == NumEntitiesBeforeCompaction);
	INFO("Compaction leaves the emptied chunk in the array");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	// The A partials summed to exactly one chunk, so one of them is now empty. A single-entity B add
	// (the batch path never consults the per-hash map) must recycle it.
	const FMassEntityHandle NewB = EntityManager->CreateEntity(FloatsArchetype, SharedValuesB);
	INFO("New B entity lands in the same archetype");
	CHECK(EntityManager->GetArchetypeForEntity(NewB) == Archetype);
	INFO("B's add recycles the compaction-emptied chunk");
	CHECK(ArchetypeData.GetChunkCount() == 3);
}

#if WITH_MASSENTITY_DEBUG

// A hint corrupted past Chunks.Num() gets reported and repaired to 0 on the next placement, which then rescans
// from the front and finds space the corrupt value would have skipped.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ChunkSpaceHint::CorruptedHintRepairs", "[Mass][ChunkSpaceHint][Debug]")
{
	REQUIRE(EntityManager);

	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk * 2, Entities);
	INFO("Setup: two exactly-full chunks");
	CHECK(ArchetypeData.GetChunkCount() == 2);

	// The freed slot must exist before the corruption: freeing one afterwards would pull the hint down and
	// erase the corrupt value. It is also what makes repair-to-0 distinguishable from repair-to-Chunks.Num():
	// only a rescan from the front finds the slot instead of appending a chunk.
	EntityManager->DestroyEntity(Entities[0]);
	ArchetypeData.DebugCorruptFirstChunkWithSpaceHint(ArchetypeData.GetChunkCount() + 7);

	FMassEntityHandle NewEntity;
	{
		// GetCheckedFirstChunkWithSpaceHint reports the corruption through testableEnsureMsgf and recovers on
		// its return value, so the repair happens with or without the automation suite's TestsInProgress
		// counter. GetCount() is deliberately not asserted: ensureMsgf is one-shot per callsite per process and
		// Catch2 randomises test order, so a sibling reaching this callsite first would consume it.
		FEnsureScope EnsureScope;
		NewEntity = EntityManager->CreateEntity(FloatsArchetype);
	}

	INFO("Added entity is valid");
	CHECK(EntityManager->IsEntityValid(NewEntity));
	INFO("Repair rescans from the front and reuses the freed slot");
	CHECK(ArchetypeData.GetChunkCount() == 2);
	INFO("Repaired hint stays at the leading chunk, which has space again");
	CHECK(ArchetypeData.DebugGetFirstChunkWithSpaceHint() == 0);
}

// Direct observation of per-hash entry lifecycle: entries advance only for their own group's scans, and a chunk
// emptying pulls every group's entry down.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ChunkSpaceHint::PerHashEntryLifecycle", "[Mass][ChunkSpaceHint][Debug]")
{
	REQUIRE(EntityManager);

	FMassArchetypeSharedFragmentValues SharedValuesA;
	SharedValuesA.Add(FSharedStruct::Make<FTestSharedFragment_Int>(10));
	SharedValuesA.Sort();
	FMassArchetypeSharedFragmentValues SharedValuesB;
	SharedValuesB.Add(FSharedStruct::Make<FTestSharedFragment_Int>(20));
	SharedValuesB.Sort();

	// A fills chunk 0 exactly, one entity at a time; nothing has advanced yet.
	const FMassEntityHandle FirstA = EntityManager->CreateEntity(FloatsArchetype, SharedValuesA);
	const FMassArchetypeHandle Archetype = EntityManager->GetArchetypeForEntity(FirstA);
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(Archetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
	INFO("Test needs chunks holding at least two entities");
	CHECK(EntitiesPerChunk >= 2);
	TArray<FMassEntityHandle> EntitiesA;
	EntitiesA.Add(FirstA);
	for (int32 Index = 1; Index < EntitiesPerChunk; ++Index)
	{
		EntitiesA.Add(EntityManager->CreateEntity(FloatsArchetype, SharedValuesA));
	}
	INFO("Setup: one exactly-full A chunk");
	CHECK(ArchetypeData.GetChunkCount() == 1);
	INFO("A's entry has had no reason to advance");
	CHECK(ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValuesA) == 0);

	// B's first add walks the full A chunk: advances the global hint and B's entry, not A's.
	const FMassEntityHandle LoneB = EntityManager->CreateEntity(FloatsArchetype, SharedValuesB);
	INFO("B's add appended a chunk");
	CHECK(ArchetypeData.GetChunkCount() == 2);
	INFO("Global hint advanced past the full chunk");
	CHECK(ArchetypeData.DebugGetFirstChunkWithSpaceHint() == 1);
	INFO("B's entry advanced past the full A chunk");
	CHECK(ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValuesB) == 1);
	INFO("A's entry is unaffected by B's scan");
	CHECK(ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValuesA) == 0);

	// An A add walks B's partial chunk: advances A's entry past it, leaves B's alone.
	EntityManager->CreateEntity(FloatsArchetype, SharedValuesA);
	INFO("A's add appended a chunk");
	CHECK(ArchetypeData.GetChunkCount() == 3);
	INFO("A's entry advanced past B's partial chunk");
	CHECK(ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValuesA) == 2);
	INFO("B's entry is unaffected by A's scan");
	CHECK(ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValuesB) == 1);

	// Emptying B's chunk pulls every entry down to it, not just B's. (The global hint was already at 1, so
	// its pull-down is not observable here - the next step covers it.)
	EntityManager->DestroyEntity(LoneB);
	INFO("Emptied mid-array chunk stays in the array");
	CHECK(ArchetypeData.GetChunkCount() == 3);
	INFO("A's entry was swept down by the emptied chunk");
	CHECK(ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValuesA) == 1);

	// Emptying the exactly-full chunk 0 sits below both hints, making the global pull-down observable.
	EntityManager->BatchDestroyEntities(EntitiesA);
	INFO("Global hint pulled down to the emptied full chunk");
	CHECK(ArchetypeData.DebugGetFirstChunkWithSpaceHint() == 0);
	INFO("A's entry pulled down as well");
	CHECK(ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValuesA) == 0);
	INFO("B's entry pulled down as well");
	CHECK(ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValuesB) == 0);
}

// Compaction trims the trailing chunk it empties, which makes the InvalidateChunkSpaceHint sweep on that chunk
// load-bearing: a per-hash entry that sat at the old chunk count has to be pulled down by it, or the next add of
// that group reports the entry as past Chunks.Num().
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ChunkSpaceHint::CompactionTrimKeepsHintsInRange", "[Mass][ChunkSpaceHint][Debug]")
{
	REQUIRE(EntityManager);

	FMassArchetypeSharedFragmentValues SharedValuesA;
	SharedValuesA.Add(FSharedStruct::Make<FTestSharedFragment_Int>(10));
	SharedValuesA.Sort();
	FMassArchetypeSharedFragmentValues SharedValuesB;
	SharedValuesB.Add(FSharedStruct::Make<FTestSharedFragment_Int>(20));
	SharedValuesB.Sort();

	const FMassEntityHandle FirstA = EntityManager->CreateEntity(FloatsArchetype, SharedValuesA);
	const FMassArchetypeHandle Archetype = EntityManager->GetArchetypeForEntity(FirstA);
	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(Archetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
	INFO("Test needs chunks holding at least four entities");
	REQUIRE(EntitiesPerChunk >= 4);

	// Chunk 0: full A. Chunk 1: full B, added one at a time so B's entry tracks it. Chunk 2: full A.
	TArray<FMassEntityHandle> LeadingA;
	LeadingA.Add(FirstA);
	EntityManager->BatchCreateEntities(Archetype, SharedValuesA, EntitiesPerChunk - 1, LeadingA);
	for (int32 Index = 0; Index < EntitiesPerChunk; ++Index)
	{
		EntityManager->CreateEntity(FloatsArchetype, SharedValuesB);
	}
	TArray<FMassEntityHandle> TrailingA;
	EntityManager->BatchCreateEntities(Archetype, SharedValuesA, EntitiesPerChunk, TrailingA);
	INFO("Setup: full A, full B and full A chunks");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	// A B add scans past the full chunks and appends chunk 3. Destroying it trims chunk 3 again but leaves
	// B's entry at 3, the chunk count.
	const FMassEntityHandle ExtraB = EntityManager->CreateEntity(FloatsArchetype, SharedValuesB);
	EntityManager->DestroyEntity(ExtraB);
	INFO("Setup: the extra B chunk is trimmed");
	CHECK(ArchetypeData.GetChunkCount() == 3);
	INFO("Setup: B's entry sits at the chunk count");
	CHECK(ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValuesB) == 3);

	// Leave chunk 0 a quarter full and chunk 2 three-quarters full, so compaction drains chunk 2, the trailing one.
	const int32 Quarter = EntitiesPerChunk / 4;
	EntityManager->BatchDestroyEntities(MakeArrayView(LeadingA.GetData(), EntitiesPerChunk - Quarter));
	EntityManager->BatchDestroyEntities(MakeArrayView(TrailingA.GetData(), Quarter));

	EntityManager->DoEntityCompaction(TNumericLimits<double>::Max());
	INFO("Compaction trims the trailing chunk it emptied");
	CHECK(ArchetypeData.GetChunkCount() == 2);
	INFO("The emptied chunk's sweep keeps B's entry within the trimmed chunk count");
	CHECK(ArchetypeData.DebugGetChunkSpaceHintForValues(SharedValuesB) == 2);

	const FMassEntityHandle NewB = EntityManager->CreateEntity(FloatsArchetype, SharedValuesB);
	INFO("New B entity lands in the same archetype");
	CHECK(EntityManager->GetArchetypeForEntity(NewB) == Archetype);
	INFO("The single B add appends a chunk");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	TArray<FMassEntityHandle> MoreB;
	EntityManager->BatchCreateEntities(Archetype, SharedValuesB, EntitiesPerChunk - 1, MoreB);
	INFO("The batch B add fills the new B chunk");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	EntityManager->CreateEntity(FloatsArchetype, SharedValuesA);
	INFO("The single A add appends a chunk");
	CHECK(ArchetypeData.GetChunkCount() == 4);

	TArray<FMassEntityHandle> MoreA;
	EntityManager->BatchCreateEntities(Archetype, SharedValuesA, EntitiesPerChunk - 1, MoreA);
	INFO("The batch A add fills the new A chunk");
	CHECK(ArchetypeData.GetChunkCount() == 4);
	INFO("Every chunk ends up full");
	CHECK(ArchetypeData.GetNumEntities() == EntitiesPerChunk * 4);
}

// The batch placement scan advances the global hint over the exactly-full chunks it walks, the same as the
// single-entity scan. Without it the hint stays at 0 on archetypes only ever filled in batches, and every
// per-range reseed re-walks the chunks already filled.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ChunkSpaceHint::BatchAdvancesHint", "[Mass][ChunkSpaceHint][Debug]")
{
	REQUIRE(EntityManager);

	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();

	// Each range after the first reseeds at the chunk the previous one filled, walks it, and appends the next.
	// The third chunk is filled exactly and never re-walked, so the hint stops one short of the chunk count.
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk * 3, Entities);
	INFO("Setup: three exactly-full chunks");
	CHECK(ArchetypeData.GetChunkCount() == 3);
	INFO("Hint advanced over the two full chunks the batch re-walked");
	CHECK(ArchetypeData.DebugGetFirstChunkWithSpaceHint() == 2);

	// This batch seeds at the hint, walks the last full chunk and appends past it.
	TArray<FMassEntityHandle> Extra;
	EntityManager->BatchCreateEntities(FloatsArchetype, 1, Extra);
	INFO("The batch appended a fourth chunk");
	CHECK(ArchetypeData.GetChunkCount() == 4);
	INFO("Hint names the appended chunk, the only one with space");
	CHECK(ArchetypeData.DebugGetFirstChunkWithSpaceHint() == 3);
}

#endif // WITH_MASSENTITY_DEBUG

// The batch scan stops at a matching empty chunk even when a later chunk of the same group still has room, so
// it recycles rather than packs. Filling the later chunk instead would cost the empty one: the next range
// reseeds at the chunk this one filled and can no longer reach anything below it, forcing an extra chunk.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ChunkSpaceHint::BatchStopsAtMatchingEmptyChunk", "[Mass][ChunkSpaceHint]")
{
	REQUIRE(EntityManager);

	FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
	const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
	REQUIRE(EntitiesPerChunk >= 2);

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk * 3, Entities);
	INFO("Setup: three exactly-full chunks");
	CHECK(ArchetypeData.GetChunkCount() == 3);

	// Empty the leading chunk and open one slot in the trailing chunk, so the scan meets a matching empty
	// chunk first and a same-group chunk with room afterwards.
	EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData(), EntitiesPerChunk));
	EntityManager->DestroyEntity(Entities.Last());
	INFO("Setup: emptied leading chunk stays in the array");
	CHECK(ArchetypeData.GetChunkCount() == 3);
	INFO("Setup: one chunk is empty");
	CHECK(ArchetypeData.GetNonEmptyChunkCount() == 2);

	TArray<FMassEntityHandle> Refill;
	EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk, Refill);
	// Packing the trailing chunk's single slot first would put the leading chunk out of reach of the next
	// range, which would then append a fourth.
	INFO("The batch recycles the empty chunk rather than appending");
	CHECK(ArchetypeData.GetChunkCount() == 3);
	INFO("Alongside the three-chunk count, no chunk is left empty");
	CHECK(ArchetypeData.GetNonEmptyChunkCount() == 3);
	INFO("Every refilled entity lands in the recycled leading chunk, leaving the trailing chunk's slot free");
	const int32 NumOutsideLeadingChunk = IntCastChecked<int32>(Algo::CountIf(Refill, [&ArchetypeData, EntitiesPerChunk](const FMassEntityHandle Entity)
		{
			return ArchetypeData.GetInternalIndexForEntityChecked(Entity.Index) >= EntitiesPerChunk;
		}));
	CHECK(NumOutsideLeadingChunk == 0);
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
