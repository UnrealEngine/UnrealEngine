// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Iris/ReplicationSystem/FlatInternalIndexLists.h"
#include "Iris/ReplicationSystem/NetDependencyData.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Math/RandomStream.h"
#include "Net/Core/NetBitArray.h"

#if UE_NET_WITH_LOW_LEVEL_TESTS

namespace UE::Net::Private
{

namespace FlatInternalIndexListsTest
{

/** Indices per owner in the order they were added. */
using FReferenceLists = TMap<FInternalNetRefIndex, TArray<FInternalNetRefIndex>>;

static bool AreListsEqual(TConstArrayView<FInternalNetRefIndex> List, TConstArrayView<FInternalNetRefIndex> ExpectedList)
{
	if (List.Num() != ExpectedList.Num())
	{
		return false;
	}

	for (int32 It = 0; It < List.Num(); ++It)
	{
		if (List[It] != ExpectedList[It])
		{
			return false;
		}
	}

	return true;
}

static bool AreDependentObjectListsEqual(TConstArrayView<FDependentObjectInfo> List, TConstArrayView<FDependentObjectInfo> ExpectedList)
{
	if (List.Num() != ExpectedList.Num())
	{
		return false;
	}

	for (int32 It = 0; It < List.Num(); ++It)
	{
		if (List[It].NetRefIndex != ExpectedList[It].NetRefIndex || List[It].SchedulingHint != ExpectedList[It].SchedulingHint)
		{
			return false;
		}
	}

	return true;
}

/** Returns the number of objects whose list differs from the reference. */
static uint32 CountMismatchingOwners(const FFlatInternalIndexLists& Lists, const FReferenceLists& Reference, uint32 MaxInternalIndex)
{
	uint32 MismatchCount = 0U;
	for (FInternalNetRefIndex ObjectIndex = 0U; ObjectIndex < MaxInternalIndex; ++ObjectIndex)
	{
		const TArray<FInternalNetRefIndex>* ExpectedList = Reference.Find(ObjectIndex);
		const bool bExpectList = ExpectedList && !ExpectedList->IsEmpty();
		if (Lists.HasOwnedList(ObjectIndex) != bExpectList)
		{
			++MismatchCount;
		}
		else if (bExpectList && !AreListsEqual(Lists.GetOwnedList(ObjectIndex), *ExpectedList))
		{
			++MismatchCount;
		}
	}

	return MismatchCount;
}

}

UE_NET_TEST(FlatInternalIndexLists, ListsKeepTheOrderTheIndicesWereAddedIn)
{
	FFlatInternalIndexLists Lists;
	Lists.Init(128U);

	Lists.Add(40U, 3U);
	Lists.Add(5U, 12U);
	Lists.Add(40U, 1U);
	Lists.Add(5U, 7U);
	Lists.Add(100U, 2U);

	const FInternalNetRefIndex ExpectedListOf5[] = { 12U, 7U };
	const FInternalNetRefIndex ExpectedListOf40[] = { 3U, 1U };
	const FInternalNetRefIndex ExpectedListOf100[] = { 2U };
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(5U), ExpectedListOf5));
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(40U), ExpectedListOf40));
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(100U), ExpectedListOf100));
}

UE_NET_TEST(FlatInternalIndexLists, RemovingIndexKeepsTheOrderOfTheOthers)
{
	FFlatInternalIndexLists Lists;
	Lists.Init(64U);

	Lists.Add(1U, 10U);
	Lists.Add(1U, 11U);
	Lists.Add(1U, 12U);
	Lists.Remove(1U, 11U);

	const FInternalNetRefIndex ExpectedList[] = { 10U, 12U };
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(1U), ExpectedList));
}

UE_NET_TEST(FlatInternalIndexLists, RemovingLastIndexRemovesOwner)
{
	FFlatInternalIndexLists Lists;
	Lists.Init(64U);

	Lists.Add(1U, 10U);
	Lists.Add(2U, 20U);
	Lists.Remove(1U, 10U);

	UE_NET_ASSERT_FALSE(Lists.HasOwnedList(1U));
	UE_NET_ASSERT_TRUE(Lists.GetOwnedList(1U).IsEmpty());

	const FInternalNetRefIndex ExpectedListOf2[] = { 20U };
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(2U), ExpectedListOf2));
}

UE_NET_TEST(FlatInternalIndexLists, RemovingDoesNotMoveOtherLists)
{
	FFlatInternalIndexLists Lists;
	Lists.Init(4096U);

	for (FInternalNetRefIndex OwnerIndex = 1U; OwnerIndex < 4096U; OwnerIndex += 7U)
	{
		Lists.Add(OwnerIndex, OwnerIndex + 1U);
		Lists.Add(OwnerIndex, OwnerIndex + 2U);
	}

	const TConstArrayView<FInternalNetRefIndex> ListOf8 = Lists.GetOwnedList(8U);
	for (FInternalNetRefIndex OwnerIndex = 15U; OwnerIndex + 7U < 4096U; OwnerIndex += 7U)
	{
		Lists.Remove(OwnerIndex, OwnerIndex + 1U);
		Lists.RemoveOwnedList(OwnerIndex + 7U);
	}

	UE_NET_ASSERT_TRUE(Lists.GetOwnedList(8U).GetData() == ListOf8.GetData());
	UE_NET_ASSERT_EQ(Lists.GetOwnedList(8U).Num(), 2);
}

UE_NET_TEST(FlatInternalIndexLists, AddingDoesNotMoveListsInOtherBlocks)
{
	FFlatInternalIndexLists Lists;
	Lists.Init(4096U);

	Lists.Add(8U, 9U);
	Lists.Add(8U, 10U);
	const TConstArrayView<FInternalNetRefIndex> ListOf8 = Lists.GetOwnedList(8U);

	// Grows, moves and compacts the lists of the next block of 1024 internal indices many times.
	for (FInternalNetRefIndex OwnerIndex = 1024U; OwnerIndex < 2048U; ++OwnerIndex)
	{
		Lists.Add(OwnerIndex, OwnerIndex + 1U);
		Lists.Add(1024U, OwnerIndex);
	}

	UE_NET_ASSERT_TRUE(Lists.GetOwnedList(8U).GetData() == ListOf8.GetData());
	const FInternalNetRefIndex ExpectedListOf8[] = { 9U, 10U };
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(8U), ExpectedListOf8));
	UE_NET_ASSERT_EQ(Lists.GetOwnedList(1024U).Num(), 1025);
}

UE_NET_TEST(FlatInternalIndexLists, OwnersInDifferentBlocksAreFound)
{
	FFlatInternalIndexLists Lists;
	Lists.Init(8192U);

	// Owners added out of order around the boundaries of blocks of 1024 internal indices.
	const FInternalNetRefIndex OwnerIndices[] = { 5000U, 1024U, 1023U, 3U, 2047U, 2048U, 1055U, 1056U, 8191U, 0U };
	for (const FInternalNetRefIndex OwnerIndex : OwnerIndices)
	{
		Lists.Add(OwnerIndex, OwnerIndex + 1U);
	}

	for (const FInternalNetRefIndex OwnerIndex : OwnerIndices)
	{
		const FInternalNetRefIndex ExpectedList[] = { OwnerIndex + 1U };
		UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(OwnerIndex), ExpectedList));
	}

	// Removing owners early in a block must not affect the later owners of the block.
	Lists.RemoveOwnedList(1024U);
	Lists.Remove(1023U, 1024U);
	const FInternalNetRefIndex ExpectedListOf1055[] = { 1056U };
	const FInternalNetRefIndex ExpectedListOf2047[] = { 2048U };
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(1055U), ExpectedListOf1055));
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(2047U), ExpectedListOf2047));
	UE_NET_ASSERT_FALSE(Lists.HasOwnedList(1024U));
	UE_NET_ASSERT_FALSE(Lists.HasOwnedList(1023U));
}

UE_NET_TEST(FlatInternalIndexLists, ForAllOwnedListsVisitsOwnersSetInLaterWords)
{
	FFlatInternalIndexLists Lists;
	Lists.Init(4096U);

	const FInternalNetRefIndex OwnerIndices[] = { 2000U, 40U, 3U, 1030U, 5U };
	for (const FInternalNetRefIndex OwnerIndex : OwnerIndices)
	{
		Lists.Add(OwnerIndex, OwnerIndex + 1U);
	}

	FNetBitArray Objects(4096U);
	Objects.SetBit(5U);
	Objects.SetBit(6U);

	TArray<FInternalNetRefIndex> VisitedOwners;
	bool bAllListsMatch = true;
	Lists.ForAllOwnedLists(MakeNetBitArrayView(Objects), [&Lists, &Objects, &VisitedOwners, &bAllListsMatch](FInternalNetRefIndex OwnerIndex, TConstArrayView<FInternalNetRefIndex> List)
	{
		VisitedOwners.Add(OwnerIndex);
		bAllListsMatch = bAllListsMatch && FlatInternalIndexListsTest::AreListsEqual(List, Lists.GetOwnedList(OwnerIndex));

		// 3 is in the word that is being visited, 40 and 1030 are in later words and blocks.
		if (OwnerIndex == 5U)
		{
			Objects.SetBit(3U);
			Objects.SetBit(40U);
		}
		else if (OwnerIndex == 40U)
		{
			Objects.SetBit(1030U);
		}
	});

	const FInternalNetRefIndex ExpectedVisitedOwners[] = { 5U, 40U, 1030U };
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(VisitedOwners, ExpectedVisitedOwners));
	UE_NET_ASSERT_TRUE(bAllListsMatch);
}

UE_NET_TEST(FlatInternalIndexLists, OwnersSurviveMaxInternalIndexIncrease)
{
	FFlatInternalIndexLists Lists;
	// Ends one word into the second block, which the increase continues.
	Lists.Init(1056U);

	// Owner 5 gives owner 33 a count of preceding owners in its block, which the increase must keep.
	Lists.Add(5U, 7U);
	Lists.Add(33U, 2U);
	Lists.Add(1030U, 5U);
	Lists.OnMaxInternalNetRefIndexIncreased(4096U);
	Lists.Add(2000U, 3U);
	Lists.Add(1100U, 4U);
	Lists.Add(1025U, 6U);

	const FInternalNetRefIndex ExpectedListOf5[] = { 7U };
	const FInternalNetRefIndex ExpectedListOf33[] = { 2U };
	const FInternalNetRefIndex ExpectedListOf1030[] = { 5U };
	const FInternalNetRefIndex ExpectedListOf2000[] = { 3U };
	const FInternalNetRefIndex ExpectedListOf1100[] = { 4U };
	const FInternalNetRefIndex ExpectedListOf1025[] = { 6U };
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(5U), ExpectedListOf5));
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(33U), ExpectedListOf33));
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(1030U), ExpectedListOf1030));
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(2000U), ExpectedListOf2000));
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(1100U), ExpectedListOf1100));
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreListsEqual(Lists.GetOwnedList(1025U), ExpectedListOf1025));
}

UE_NET_TEST(FlatInternalIndexLists, MatchesReferenceAfterRandomUpdates)
{
	using namespace FlatInternalIndexListsTest;

	constexpr uint32 InitialMaxInternalIndex = 2080U;
	constexpr uint32 MaxInternalIndex = 6144U;
	constexpr uint32 ObjectCount = 600U;
	constexpr uint32 OperationCount = 4000U;

	const FRandomStream RandomStream(1);
	FFlatInternalIndexLists Lists;
	Lists.Init(InitialMaxInternalIndex);
	FReferenceLists Reference;

	// Spreading the objects over the index range spreads the owners over many words and blocks.
	TArray<FInternalNetRefIndex> ObjectIndices;
	for (uint32 ObjectIt = 0U; ObjectIt < ObjectCount; ++ObjectIt)
	{
		ObjectIndices.Add(1U + ObjectIt * (MaxInternalIndex - 1U) / ObjectCount);
	}

	// Only objects below the current max internal index can be used.
	uint32 CurrentMaxInternalIndex = InitialMaxInternalIndex;
	int32 UsableObjectCount = 0;
	auto UpdateUsableObjectCount = [&ObjectIndices, &CurrentMaxInternalIndex, &UsableObjectCount]()
	{
		while (UsableObjectCount < ObjectIndices.Num() && ObjectIndices[UsableObjectCount] < CurrentMaxInternalIndex)
		{
			++UsableObjectCount;
		}
	};
	UpdateUsableObjectCount();

	uint32 MismatchingOwnerCount = 0U;
	for (uint32 OperationIt = 0U; OperationIt < OperationCount; ++OperationIt)
	{
		if (OperationIt == OperationCount / 2U)
		{
			CurrentMaxInternalIndex = MaxInternalIndex;
			Lists.OnMaxInternalNetRefIndexIncreased(CurrentMaxInternalIndex);
			UpdateUsableObjectCount();
		}

		const int32 OwnerIt = RandomStream.RandRange(0, UsableObjectCount - 1);
		const int32 IndexIt = (OwnerIt + RandomStream.RandRange(1, UsableObjectCount - 1)) % UsableObjectCount;
		const FInternalNetRefIndex OwnerIndex = ObjectIndices[OwnerIt];
		const FInternalNetRefIndex Index = ObjectIndices[IndexIt];
		TArray<FInternalNetRefIndex>& ReferenceList = Reference.FindOrAdd(OwnerIndex);

		const int32 Operation = RandomStream.RandRange(0, 9);
		if (Operation < 6)
		{
			if (!ReferenceList.Contains(Index))
			{
				Lists.Add(OwnerIndex, Index);
				ReferenceList.Add(Index);
			}
		}
		else if (Operation < 9)
		{
			if (!ReferenceList.IsEmpty())
			{
				const FInternalNetRefIndex RemovedIndex = ReferenceList[RandomStream.RandRange(0, ReferenceList.Num() - 1)];
				Lists.Remove(OwnerIndex, RemovedIndex);
				ReferenceList.Remove(RemovedIndex);
			}
		}
		else
		{
			Lists.RemoveOwnedList(OwnerIndex);
			ReferenceList.Reset();
		}

		MismatchingOwnerCount += CountMismatchingOwners(Lists, Reference, CurrentMaxInternalIndex);
	}

	UE_NET_ASSERT_EQ(MismatchingOwnerCount, 0U);
}

UE_NET_TEST(FlatInternalIndexLists, SchedulingHintsSurviveMovesAndCompaction)
{
	constexpr uint32 OwnerCount = 3U;
	constexpr uint32 AddCountPerOwner = 32U;
	constexpr uint32 SchedulingHintCount = 3U;
	const FInternalNetRefIndex OwnerIndices[OwnerCount] = { 40U, 5U, 200U };

	FFlatDependentObjectLists Lists;
	Lists.Init(256U);
	TArray<FDependentObjectInfo> ExpectedLists[OwnerCount];

	// Adding to the owners in turn moves their lists to the end, which soon triggers compaction.
	for (uint32 AddIt = 0U; AddIt < AddCountPerOwner; ++AddIt)
	{
		for (uint32 OwnerIt = 0U; OwnerIt < OwnerCount; ++OwnerIt)
		{
			const FDependentObjectInfo Info{ .NetRefIndex = 100U + AddIt * OwnerCount + OwnerIt, .SchedulingHint = static_cast<EDependentObjectSchedulingHint>((AddIt + OwnerIt) % SchedulingHintCount) };
			Lists.Add(OwnerIndices[OwnerIt], Info);
			ExpectedLists[OwnerIt].Add(Info);
		}
	}

	for (uint32 OwnerIt = 0U; OwnerIt < OwnerCount; ++OwnerIt)
	{
		UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreDependentObjectListsEqual(Lists.GetOwnedList(OwnerIndices[OwnerIt]), ExpectedLists[OwnerIt]));
	}
}

UE_NET_TEST(FlatInternalIndexLists, RemovingDependentObjectKeepsTheOrderAndHintsOfTheOthers)
{
	FFlatDependentObjectLists Lists;
	Lists.Init(64U);

	const FDependentObjectInfo Infos[] =
	{
		{ .NetRefIndex = 10U, .SchedulingHint = EDependentObjectSchedulingHint::ScheduleBeforeParent },
		{ .NetRefIndex = 11U, .SchedulingHint = EDependentObjectSchedulingHint::Default },
		{ .NetRefIndex = 12U, .SchedulingHint = EDependentObjectSchedulingHint::ScheduleBeforeParentIfInitialState },
	};
	for (const FDependentObjectInfo& Info : Infos)
	{
		Lists.Add(1U, Info);
	}
	Lists.Remove(1U, 11U);

	const FDependentObjectInfo ExpectedList[] = { Infos[0], Infos[2] };
	UE_NET_ASSERT_TRUE(FlatInternalIndexListsTest::AreDependentObjectListsEqual(Lists.GetOwnedList(1U), ExpectedList));
}

}

#endif
