// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/EntityManager.h"
#include "MassEntityTestTypes.h"
#include "MassArchetypeData.h"
#include "Mass/ArchetypeTypes.h"
#include "Math/RandomStream.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

// FMassArchetypeData::DebugGetMaxPartialChunksPerGroup, which these tests read chunk populations through, exists only with WITH_MASSENTITY_DEBUG
#if WITH_MASSENTITY_DEBUG

namespace FMassCompactionSkipTest
{

// Placement opening a chunk raises the flag, and a completed pass clears it and leaves at most one partial chunk per shared-values group.
struct FCompactionSkip_CompletedPassClearsFlag : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
		AITEST_TRUE("Test needs chunks holding at least two entities", EntitiesPerChunk >= 2);

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk * 2, Entities);
		EntityManager->DoEntityCompaction(TNumericLimits<double>::Max());
		AITEST_FALSE("Setup: two full chunks, settled", ArchetypeData.MayHaveCompactableChunks());

		EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk / 2, Entities);
		AITEST_TRUE("Placement opening a chunk raises the flag", ArchetypeData.MayHaveCompactableChunks());

		EntityManager->DoEntityCompaction(TNumericLimits<double>::Max());
		AITEST_FALSE("A completed pass clears the flag", ArchetypeData.MayHaveCompactableChunks());
		AITEST_EQUAL("A cleared flag means at most one partial chunk", ArchetypeData.DebugGetMaxPartialChunksPerGroup(), 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompactionSkip_CompletedPassClearsFlag, "System.Mass.CompactionSkip.CompletedPassClearsFlag");

// Only a full chunk turning partial adds a partial chunk on removal; draining an already partial chunk does not.
struct FCompactionSkip_RemovalRaisesOnlyFullToPartial : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
		AITEST_TRUE("Test needs chunks holding at least four entities", EntitiesPerChunk >= 4);

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk * 3, Entities);
		EntityManager->DoEntityCompaction(TNumericLimits<double>::Max());
		AITEST_FALSE("Setup: three full chunks, settled", ArchetypeData.MayHaveCompactableChunks());

		EntityManager->DestroyEntity(Entities[0]);
		AITEST_TRUE("A full chunk turning partial raises the flag", ArchetypeData.MayHaveCompactableChunks());
		AITEST_EQUAL("The only partial chunk gives the pass nothing to move", ArchetypeData.CompactEntities(TNumericLimits<double>::Max()), 0);
		AITEST_FALSE("The pass clears the flag", ArchetypeData.MayHaveCompactableChunks());

		EntityManager->DestroyEntity(Entities[1]);
		AITEST_FALSE("Draining the partial chunk keeps the flag clear", ArchetypeData.MayHaveCompactableChunks());

		EntityManager->DestroyEntity(Entities[EntitiesPerChunk]);
		AITEST_TRUE("A second full chunk turning partial raises the flag", ArchetypeData.MayHaveCompactableChunks());
		AITEST_EQUAL("Setup: two partial chunks", ArchetypeData.DebugGetMaxPartialChunksPerGroup(), 2);
		AITEST_TRUE("The pass merges the two partial chunks", ArchetypeData.CompactEntities(TNumericLimits<double>::Max()) > 0);
		AITEST_FALSE("The pass clears the flag", ArchetypeData.MayHaveCompactableChunks());
		AITEST_EQUAL("At most one partial chunk is left", ArchetypeData.DebugGetMaxPartialChunksPerGroup(), 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompactionSkip_RemovalRaisesOnlyFullToPartial, "System.Mass.CompactionSkip.RemovalRaisesOnlyFullToPartial");

// Batch placement stops at a matching empty chunk ahead of the group's partial one, so recycling it gives the group
// a second partial chunk without any removal.
struct FCompactionSkip_RecycleBelowPartialRaises : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
		AITEST_TRUE("Test needs chunks holding at least four entities", EntitiesPerChunk >= 4);

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk * 3, Entities);
		EntityManager->BatchDestroyEntities(MakeArrayView(Entities.GetData(), EntitiesPerChunk));
		EntityManager->DestroyEntity(Entities.Last());
		EntityManager->DoEntityCompaction(TNumericLimits<double>::Max());
		AITEST_FALSE("Setup: leading chunk empty, trailing chunk the only partial one, settled", ArchetypeData.MayHaveCompactableChunks());
		AITEST_EQUAL("Setup: the emptied leading chunk stays in the array", ArchetypeData.GetChunkCount(), 3);

		TArray<FMassEntityHandle> Refill;
		EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk / 2, Refill);
		AITEST_EQUAL("The batch recycles the leading chunk instead of appending one", ArchetypeData.GetChunkCount(), 3);
		AITEST_EQUAL("Setup: the recycled chunk is a second partial one", ArchetypeData.DebugGetMaxPartialChunksPerGroup(), 2);
		AITEST_TRUE("Recycling a chunk raises the flag", ArchetypeData.MayHaveCompactableChunks());

		EntityManager->DoEntityCompaction(TNumericLimits<double>::Max());
		AITEST_EQUAL("The pass leaves at most one partial chunk", ArchetypeData.DebugGetMaxPartialChunksPerGroup(), 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompactionSkip_RecycleBelowPartialRaises, "System.Mass.CompactionSkip.RecycleBelowPartialRaises");

// A pass that runs out of time with two partial chunks left keeps the flag raised, so the next pass resumes.
struct FCompactionSkip_TimedOutPassKeepsFlag : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(FloatsArchetype);
		const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
		AITEST_TRUE("Test needs chunks holding at least four entities", EntitiesPerChunk >= 4);

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(FloatsArchetype, EntitiesPerChunk * 2, Entities);
		EntityManager->DestroyEntity(Entities[0]);
		EntityManager->DestroyEntity(Entities[EntitiesPerChunk]);
		AITEST_EQUAL("Setup: two partial chunks", ArchetypeData.DebugGetMaxPartialChunksPerGroup(), 2);

		// a zero budget ends the pass at its first clock check, before any move
		AITEST_EQUAL("A pass without time moves nothing", ArchetypeData.CompactEntities(0.0), 0);
		AITEST_TRUE("A pass that ran out of time keeps the flag", ArchetypeData.MayHaveCompactableChunks());

		AITEST_TRUE("The next pass merges the partial chunks", ArchetypeData.CompactEntities(TNumericLimits<double>::Max()) > 0);
		AITEST_FALSE("The completed pass clears the flag", ArchetypeData.MayHaveCompactableChunks());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompactionSkip_TimedOutPassKeepsFlag, "System.Mass.CompactionSkip.TimedOutPassKeepsFlag");

// Random single and batch creation and destruction over two shared-values groups, with occasional full passes: whenever
// the flag is clear, no group may hold more than one partial chunk, which is what makes skipping the archetype safe.
struct FCompactionSkip_RandomChurnKeepsInvariant : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		FMassArchetypeSharedFragmentValues SharedValues[2];
		SharedValues[0].Add(FSharedStruct::Make<FTestSharedFragment_Int>(10));
		SharedValues[0].Sort();
		SharedValues[1].Add(FSharedStruct::Make<FTestSharedFragment_Int>(20));
		SharedValues[1].Sort();

		// small chunks, so the churn crosses many chunk boundaries; the composition is unused by the other tests' archetypes
		FMassArchetypeCreationParams CreationParams;
		CreationParams.ChunkMemorySize = 1024;
		const FMassArchetypeHandle SourceArchetype = EntityManager->CreateArchetype({FTestFragment_Float::StaticStruct(), FTestFragment_Bool::StaticStruct()}, CreationParams);

		TArray<FMassEntityHandle> Entities[2];
		Entities[0].Add(EntityManager->CreateEntity(SourceArchetype, SharedValues[0]));
		const FMassArchetypeHandle Archetype = EntityManager->GetArchetypeForEntity(Entities[0][0]);
		FMassArchetypeData& ArchetypeData = FMassArchetypeHelper::ArchetypeDataFromHandleChecked(Archetype);
		const int32 EntitiesPerChunk = ArchetypeData.GetNumEntitiesPerChunk();
		AITEST_TRUE("Test needs chunks holding at least four entities", EntitiesPerChunk >= 4);

		FRandomStream RandomStream(0);
		// creation and destruction steps that end with the flag clear: the states only the raise sites keep honest
		int32 NumChurnStepsLeftClear = 0;
		constexpr int32 NumSteps = 2000;
		for (int32 Step = 0; Step < NumSteps; ++Step)
		{
			const int32 Group = RandomStream.RandRange(0, 1);
			TArray<FMassEntityHandle>& GroupEntities = Entities[Group];
			const int32 Op = RandomStream.RandRange(0, 9);
			bool bRanPass = false;
			if (Op <= 2)
			{
				const FMassEntityHandle Entity = EntityManager->CreateEntity(SourceArchetype, SharedValues[Group]);
				AITEST_EQUAL("New entity lands in the tested archetype", EntityManager->GetArchetypeForEntity(Entity), Archetype);
				GroupEntities.Add(Entity);
			}
			else if (Op <= 4)
			{
				EntityManager->BatchCreateEntities(Archetype, SharedValues[Group], RandomStream.RandRange(1, EntitiesPerChunk * 2 + EntitiesPerChunk / 2), GroupEntities);
			}
			else if (Op <= 6 && GroupEntities.Num() > 0)
			{
				const int32 Index = RandomStream.RandRange(0, GroupEntities.Num() - 1);
				EntityManager->DestroyEntity(GroupEntities[Index]);
				GroupEntities.RemoveAtSwap(Index);
			}
			else if (Op <= 8 && GroupEntities.Num() > 0)
			{
				// shuffle a random subset to the end so the batch spans several chunks in no particular order
				const int32 NumToDestroy = RandomStream.RandRange(1, FMath::Min(GroupEntities.Num(), EntitiesPerChunk * 2 + EntitiesPerChunk / 2));
				for (int32 Index = GroupEntities.Num() - 1; Index >= GroupEntities.Num() - NumToDestroy; --Index)
				{
					GroupEntities.Swap(Index, RandomStream.RandRange(0, Index));
				}
				EntityManager->BatchDestroyEntities(MakeArrayView(GroupEntities.GetData() + GroupEntities.Num() - NumToDestroy, NumToDestroy));
				GroupEntities.SetNum(GroupEntities.Num() - NumToDestroy);
			}
			else
			{
				EntityManager->DoEntityCompaction(TNumericLimits<double>::Max());
				AITEST_FALSE("A completed pass clears the flag", ArchetypeData.MayHaveCompactableChunks());
				bRanPass = true;
			}

			if (!ArchetypeData.MayHaveCompactableChunks())
			{
				NumChurnStepsLeftClear += bRanPass ? 0 : 1;
				AITEST_TRUE("A cleared flag means at most one partial chunk per shared-values group", ArchetypeData.DebugGetMaxPartialChunksPerGroup() <= 1);
			}
			AITEST_EQUAL("Entity count matches the tracked handles", ArchetypeData.GetNumEntities(), Entities[0].Num() + Entities[1].Num());
		}
		AITEST_TRUE("Creation and destruction steps left the flag clear often enough to exercise the raise sites", NumChurnStepsLeftClear > NumSteps / 100);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCompactionSkip_RandomChurnKeepsInvariant, "System.Mass.CompactionSkip.RandomChurnKeepsInvariant");

} // namespace FMassCompactionSkipTest

#endif // WITH_MASSENTITY_DEBUG

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
