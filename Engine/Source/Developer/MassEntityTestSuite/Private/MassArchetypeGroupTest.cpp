// Copyright Epic Games, Inc. All Rights Reserved.

#include "AITestsCommon.h"
#include "MassEntityTestTypes.h"
#include "MassArchetypeGroup.h"
#include "MassExecutionContext.h"
#include "Algo/Compare.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test
{

using namespace UE::Mass;

auto DescendingGroupSorter = [](const FArchetypeGroupID A, const FArchetypeGroupID B)
	{
		return A > B;
	};

struct FArchetypeGroup_SingleLevelQuery : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const int32 NumEntities = 100;

		FArchetypeGroupType GroupType = EntityManager->FinOrAddArchetypeGroupType(TEXT("TestGroup"));

		TArray<FMassEntityHandle> Entities;
		TArray<FMassEntityHandle> VerifyEntities;

		EntityManager->BatchCreateEntities(IntsArchetype, NumEntities, Entities);

		// verify assumptions regarding order of processing
		FMassEntityQuery EntityQuery(EntityManager);
		EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);

		FMassExecutionContext ExecutionContext = EntityManager->CreateExecutionContext(0);
		EntityQuery.ForEachEntityChunk(*EntityManager, ExecutionContext, [&VerifyEntities](const FMassExecutionContext& Context)
		{
			VerifyEntities.Append(Context.GetEntities());
		});

		AITEST_TRUE("Assumptions re order of entity processing is correct", Algo::Compare(Entities, VerifyEntities));

		// we're assigning each entity an individual group.
		for (int32 EntityIndex = 0; EntityIndex < Entities.Num(); ++EntityIndex)
		{
			EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType, EntityIndex), MakeArrayView(&Entities[EntityIndex], 1));
		}

		// by default the groups will be sorted in the ascending order, so the order of entities being processed should not change
		EntityQuery.GroupBy(GroupType);

		VerifyEntities.Reset();
		EntityQuery.ForEachEntityChunk(*EntityManager, ExecutionContext, [&VerifyEntities](const FMassExecutionContext& Context)
		{
			VerifyEntities.Append(Context.GetEntities());
		});
		AITEST_TRUE("After grouping the order is expected to remain the same", Algo::Compare(Entities, VerifyEntities));

		EntityQuery.ResetGrouping();
		// this grouping should result in the reversed order of entity processing.
		EntityQuery.GroupBy(GroupType, DescendingGroupSorter);

		VerifyEntities.Reset();
		EntityQuery.ForEachEntityChunk(*EntityManager, ExecutionContext, [&VerifyEntities](const FMassExecutionContext& Context)
		{
			// note that we're inserting at index 0 to end up with the ascending order of entities in the VerifyEntities array for ease of comparison
			VerifyEntities.Insert(Context.GetEntities()[0], 0);
		});
		AITEST_TRUE("After descending grouping the order matches expectations", Algo::Compare(Entities, VerifyEntities));
		
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FArchetypeGroup_SingleLevelQuery, "System.Mass.Archetype.Group.SingleLevelQuery");

struct FArchetypeGroup_MultiLevelQuery : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 GroupsNum = 3;
		constexpr int32 NumEntities = 16;
		const int32 GroupSizes[GroupsNum] = { 8, 4, 2 };
		TArray<FArchetypeGroupType> GroupTypes;
		for (int32 GroupIndex = 0; GroupIndex < GroupsNum; ++GroupIndex)
		{
			const FName GroupTypeName(*FString::Printf(TEXT("TestGroup_%d"), GroupIndex));
			GroupTypes.Add(EntityManager->FinOrAddArchetypeGroupType(GroupTypeName));
		}
		
		AITEST_NOT_EQUAL(TEXT("Two differently named group types are not expected to be equal"), GroupTypes[0], GroupTypes[1]);

		TArray<FMassEntityHandle> Entities;
		TArray<FMassEntityHandle> VerifyEntities;
		EntityManager->BatchCreateEntities(IntsArchetype, NumEntities, Entities);
		const int32 FirstEntityIndex = Entities[0].Index;

		auto GroupAssigner = [&](auto&& Self, const int32 GroupIndex, TArrayView<FMassEntityHandle> EntitiesView) -> void
		{
			if (GroupIndex < GroupsNum)
			{
				const FArchetypeGroupType& GroupType = GroupTypes[GroupIndex];
				const int32 GroupSize = GroupSizes[GroupIndex];
				int32 SubGroupIndex = 0;
				for (int32 EntityIndex = 0; EntityIndex < EntitiesView.Num(); EntityIndex += GroupSize, ++SubGroupIndex)
				{
					TArrayView<FMassEntityHandle> SubEntities = MakeArrayView(&EntitiesView[EntityIndex], GroupSize);
					EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType, SubGroupIndex), SubEntities);
					Self(Self, GroupIndex + 1, SubEntities);
				}
			}
		};

		GroupAssigner(GroupAssigner, 0, Entities);

		// at this point we have:
		// Entity	| TestGroup_0 	| TestGroup_1 	| TestGroup_2
		//  0		|		0		|		0		|		0
		//  1		|		0		|		0		|		0
		//  2		|		0		|		0		|		1
		//  3		|		0		|		0		|		1
		//  4		|		0		|		1		|		0
		//  5		|		0		|		1		|		0
		//  6		|		0		|		1		|		1
		//  7		|		0		|		1		|		1
		//  8		|		1		|		0		|		0
		//  9		|		1		|		0		|		0
		// 10		|		1		|		0		|		1
		// 11		|		1		|		0		|		1
		// 12		|		1		|		1		|		0
		// 13		|		1		|		1		|		0
		// 14		|		1		|		1		|		1
		// 15		|		1		|		1		|		1

		FMassExecutionContext ExecutionContext = EntityManager->CreateExecutionContext(0);
		FMassEntityQuery EntityQuery(EntityManager);
		EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadOnly);
		for (int32 GroupIndex = 0; GroupIndex < GroupsNum; ++GroupIndex)
		{
			const FArchetypeGroupType& GroupType = GroupTypes[GroupIndex];
			EntityQuery.GroupBy(GroupType);
		}

		VerifyEntities.Reset();
		EntityQuery.ForEachEntityChunk(*EntityManager, ExecutionContext, [&VerifyEntities](const FMassExecutionContext& Context)
		{
			VerifyEntities.Append(Context.GetEntities());
		});

		// by default we don't expect the order of entities processed to change
		AITEST_TRUE("After grouping with the default sorting the order matches expectations", Algo::Compare(Entities, VerifyEntities));
		{
			// now we're going to reverse the sorting of group TestGroup_1
			EntityQuery.ResetGrouping();
			EntityQuery.GroupBy(GroupTypes[0]);
			EntityQuery.GroupBy(GroupTypes[1], DescendingGroupSorter);
			EntityQuery.GroupBy(GroupTypes[2]);

			// here's what we expect to see with the TestGroup_1 group sorted in descending order
			const int32 ExpectedEntityIndices[NumEntities] = { 4, 5, 6, 7, 0, 1, 2, 3, 12, 13, 14, 15, 8, 9, 10, 11 };

			VerifyEntities.Reset();
			EntityQuery.ForEachEntityChunk(*EntityManager, ExecutionContext, [&VerifyEntities](const FMassExecutionContext& Context)
			{
				VerifyEntities.Append(Context.GetEntities());
			});

			for (int32 ResultIndex = 0; ResultIndex < VerifyEntities.Num(); ++ResultIndex)
			{
				AITEST_EQUAL("Sorting TestGroup_1 in a descending order yields the expected results", VerifyEntities[ResultIndex], Entities[ExpectedEntityIndices[ResultIndex]]);
			}
		}
		{
			// now we're going to reverse the sorting of the last group, TestGroup_2
			EntityQuery.ResetGrouping();
			EntityQuery.GroupBy(GroupTypes[0]);
			EntityQuery.GroupBy(GroupTypes[1]);
			EntityQuery.GroupBy(GroupTypes[2], DescendingGroupSorter);

			// here's what we expect to see with the TestGroup_1 group sorted in descending order
			const int32 ExpectedEntityIndices[NumEntities] = { 2, 3, 0, 1, 6, 7, 4, 5, 10, 11, 8, 9, 14, 15, 12, 13 };

			VerifyEntities.Reset();
			EntityQuery.ForEachEntityChunk(*EntityManager, ExecutionContext, [&VerifyEntities](const FMassExecutionContext& Context)
			{
				VerifyEntities.Append(Context.GetEntities());
			});

			for (int32 ResultIndex = 0; ResultIndex < VerifyEntities.Num(); ++ResultIndex)
			{
				AITEST_EQUAL("Sorting TestGroup_2 in a descending order yields the expected results", VerifyEntities[ResultIndex], Entities[ExpectedEntityIndices[ResultIndex]]);
			}
		}
		{
			// now we're going to reverse the sorting of the TestGroup_0 and TestGroup_1, and put the latter first
			EntityQuery.ResetGrouping();
			EntityQuery.GroupBy(GroupTypes[1], DescendingGroupSorter);
			EntityQuery.GroupBy(GroupTypes[0], DescendingGroupSorter);
			EntityQuery.GroupBy(GroupTypes[2]);

			// here's what we expect to see with the TestGroup_1 group sorted in descending order
			const int32 ExpectedEntityIndices[NumEntities] = { 12, 13, 14, 15, 4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3 };

			VerifyEntities.Reset();
			EntityQuery.ForEachEntityChunk(*EntityManager, ExecutionContext, [&VerifyEntities](const FMassExecutionContext& Context)
			{
				VerifyEntities.Append(Context.GetEntities());
			});

			for (int32 ResultIndex = 0; ResultIndex < VerifyEntities.Num(); ++ResultIndex)
			{
				AITEST_EQUAL("Sorting by TestGroup_2 and TestGroup_1 in a descending order yields the expected results", VerifyEntities[ResultIndex], Entities[ExpectedEntityIndices[ResultIndex]]);
			}
		}

		// @TODO: test sorting when some entities are missing some group types - specifically the first one being used for sorting

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FArchetypeGroup_MultiLevelQuery, "System.Mass.Archetype.Group.MultiLevelQuery");

/** This test ensures the order in which a given entity is grouped in doesn't matter. */
struct FArchetypeGroup_ApplicationOrder : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		uint32 ArbitraryNumber = 1677;

		FArchetypeGroupType GroupType1 = EntityManager->FinOrAddArchetypeGroupType(TEXT("TestGroup1"));
		FArchetypeGroupType GroupType2 = EntityManager->FinOrAddArchetypeGroupType(TEXT("TestGroup2"));

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(IntsArchetype, 2, Entities);

		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType1, ArbitraryNumber), MakeArrayView(&Entities[0], 1));
		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType2, ArbitraryNumber), MakeArrayView(&Entities[0], 1));

		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType2, ArbitraryNumber), MakeArrayView(&Entities[1], 1));
		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType1, ArbitraryNumber), MakeArrayView(&Entities[1], 1));

		FMassArchetypeHandle Archetype0 = EntityManager->GetArchetypeForEntity(Entities[0]);
		FMassArchetypeHandle Archetype1 = EntityManager->GetArchetypeForEntity(Entities[1]);

		AITEST_EQUAL("Final archetype target is independent of order of entity grouping", Archetype0, Archetype1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FArchetypeGroup_ApplicationOrder, "System.Mass.Archetype.Group.ApplicationOrder");

struct FArchetypeGroup_Equivalence : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		uint32 ArbitraryNumber = 1677;

		FArchetypeGroupType GroupType1 = EntityManager->FinOrAddArchetypeGroupType(TEXT("TestGroup1"));
		FArchetypeGroupType GroupType2 = EntityManager->FinOrAddArchetypeGroupType(TEXT("TestGroup2"));

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(IntsArchetype, 2, Entities);

		// the first entity only gets the first group
		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType1, ArbitraryNumber), MakeArrayView(&Entities[0], 1));
		
		// the second one gets two and then gets removed from the latter group
		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType1, ArbitraryNumber), MakeArrayView(&Entities[1], 1));
		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType2, ArbitraryNumber), MakeArrayView(&Entities[1], 1));
		EntityManager->RemoveEntityFromGroupType(Entities[1], GroupType2);

		FMassArchetypeHandle Archetype0 = EntityManager->GetArchetypeForEntity(Entities[0]);
		FMassArchetypeHandle Archetype1 = EntityManager->GetArchetypeForEntity(Entities[1]);

		AITEST_EQUAL("The archetypes with groups created directly and with groups modifications", Archetype0, Archetype1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FArchetypeGroup_Equivalence, "System.Mass.Archetype.Group.Equivalence");

/** Ensuring that grouping an entity moves it to a different archetype*/
struct FArchetypeGroup_NewArchetype : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		uint32 ArbitraryNumber = 1677;

		FArchetypeGroupType GroupType = EntityManager->FinOrAddArchetypeGroupType(TEXT("TestGroup"));

		const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);

		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType, ArbitraryNumber), MakeArrayView(&Entity, 1));
		FMassArchetypeHandle ArchetypeGroup0 = EntityManager->GetArchetypeForEntity(Entity);
		AITEST_NOT_EQUAL("Adding an entity to a group of any type makes it change archetypes", ArchetypeGroup0, IntsArchetype);

		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType, ArbitraryNumber + 1), MakeArrayView(&Entity, 1));
		FMassArchetypeHandle ArchetypeGroup1 = EntityManager->GetArchetypeForEntity(Entity);
		AITEST_NOT_EQUAL("Switching an entity to a different instance of the given group type makes it change archetypes", ArchetypeGroup0, ArchetypeGroup1);

		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType, ArbitraryNumber), MakeArrayView(&Entity, 1));
		FMassArchetypeHandle ArchetypeGroup0B = EntityManager->GetArchetypeForEntity(Entity);
		AITEST_EQUAL("Switching an entity to back to the original group instance makes it change archetypes back to the previous one", ArchetypeGroup0, ArchetypeGroup0B);

		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupType, ArbitraryNumber), MakeArrayView(&Entity, 1));
		FMassArchetypeHandle ArchetypeGroup0C = EntityManager->GetArchetypeForEntity(Entity);
		AITEST_EQUAL("Attempting to add an entity to a group it's already in results in noop", ArchetypeGroup0, ArchetypeGroup0C);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FArchetypeGroup_NewArchetype, "System.Mass.Archetype.Group.NewArchetype");

struct FArchetypeGroup_NonGroupChange : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		uint32 ArbitraryNumber = 1677;

		FArchetypeGroupType GroupType = EntityManager->FinOrAddArchetypeGroupType(TEXT("TestGroup"));
		const FArchetypeGroupHandle TargetGroupHandle(GroupType, ArbitraryNumber);

		const FMassEntityHandle Entity = EntityManager->CreateEntity(IntsArchetype);
		
		EntityManager->BatchGroupEntities(TargetGroupHandle, MakeArrayView(&Entity, 1));
		FMassArchetypeHandle ArchetypeGroup = EntityManager->GetArchetypeForEntity(Entity);

		EntityManager->AddTagToEntity(Entity, FTestTag_A::StaticStruct());

		FMassArchetypeHandle ArchetypeTagGroup = EntityManager->GetArchetypeForEntity(Entity);
		AITEST_NOT_EQUAL("The archetype before and after the move", ArchetypeGroup, ArchetypeTagGroup);

		const FArchetypeGroupHandle FinalGroupHandle = EntityManager->GetGroupForEntity(Entity, GroupType);
		AITEST_EQUAL("Entity's group handle before and after tagging", TargetGroupHandle, FinalGroupHandle);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FArchetypeGroup_NonGroupChange, "System.Mass.Archetype.Group.AddTag");

/** Ensuring that grouping an entity moves it to a different archetype*/
struct FArchetypeGroup_Remove : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		constexpr uint32 ArbitraryNumber = 1677;
		const FArchetypeGroupType GroupTypeA = EntityManager->FinOrAddArchetypeGroupType(TEXT("TestGroupA"));
		const FArchetypeGroupType GroupTypeB = EntityManager->FinOrAddArchetypeGroupType(TEXT("TestGroupB"));
		const FMassArchetypeHandle OriginalArchetype = IntsArchetype;

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(OriginalArchetype, 2, Entities);

		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupTypeA, ArbitraryNumber), Entities);
		const FMassArchetypeHandle ArchetypeGroupA = EntityManager->GetArchetypeForEntity(Entities[0]);
		EntityManager->BatchGroupEntities(FArchetypeGroupHandle(GroupTypeB, ArbitraryNumber), Entities);
		const FMassArchetypeHandle ArchetypeGroupAB = EntityManager->GetArchetypeForEntity(Entities[0]);

		{
			EntityManager->RemoveEntityFromGroupType(Entities[0], GroupTypeA);
			const FMassArchetypeHandle ArchetypeGroupNoA = EntityManager->GetArchetypeForEntity(Entities[0]);

			const FArchetypeGroups& GroupsNoA = EntityManager->GetGroupsForArchetype(ArchetypeGroupNoA);
			AITEST_TRUE("After removing group A from AB entity it's still in group B", GroupsNoA.ContainsType(GroupTypeB));
			AITEST_FALSE("After removing group A from AB entity it's still in group A", GroupsNoA.ContainsType(GroupTypeA));

			EntityManager->RemoveEntityFromGroupType(Entities[0], GroupTypeB);
			const FMassArchetypeHandle ArchetypeNoGroups = EntityManager->GetArchetypeForEntity(Entities[0]);
			AITEST_EQUAL("The archetype after removing the entity from both groups; and the original archetype, scenario 1", ArchetypeNoGroups, OriginalArchetype);
		}
		{
			// let's do the same in the other order, first remove B then A
			EntityManager->RemoveEntityFromGroupType(Entities[1], GroupTypeB);
			const FMassArchetypeHandle ArchetypeGroupNoB = EntityManager->GetArchetypeForEntity(Entities[1]);

			const FArchetypeGroups& GroupsNoB = EntityManager->GetGroupsForArchetype(ArchetypeGroupNoB);
			AITEST_FALSE("After removing group B from AB entity it's still in group B", GroupsNoB.ContainsType(GroupTypeB));
			AITEST_TRUE("After removing group B from AB entity it's still in group A", GroupsNoB.ContainsType(GroupTypeA));

			EntityManager->RemoveEntityFromGroupType(Entities[1], GroupTypeA);
			const FMassArchetypeHandle ArchetypeNoGroups = EntityManager->GetArchetypeForEntity(Entities[1]);
			AITEST_EQUAL("The archetype after removing the entity from both groups; and the original archetype, scenario 2", ArchetypeNoGroups, OriginalArchetype);
		}

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FArchetypeGroup_Remove, "System.Mass.Archetype.Group.Remove");

} // UE::Mass::Test

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
