// Copyright Epic Games, Inc. All Rights Reserved.

#include "AITestsCommon.h"
#include "Mass/EntityManager.h"
#include "MassEntityTestTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::Coverage
{

struct FSharedValues_Replace : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		FMassArchetypeSharedFragmentValues SharedValues;
		const FSharedStruct OriginalShared = FSharedStruct::Make<FTestSharedFragment_Int>(10);
		SharedValues.Add(OriginalShared);

		// Verify original value
		const FTestSharedFragment_Int* Data = SharedValues.GetSharedFragmentStruct(FTestSharedFragment_Int::StaticStruct()).GetPtr<FTestSharedFragment_Int>();
		AITEST_NOT_NULL("Original shared data accessible", Data);
		AITEST_EQUAL("Original value is 10", Data->Value, 10);

		// Replace with new value
		const FSharedStruct ReplacementShared = FSharedStruct::Make<FTestSharedFragment_Int>(42);
		SharedValues.ReplaceSharedFragments(MakeArrayView(&ReplacementShared, 1));

		// Verify replaced value
		const FTestSharedFragment_Int* ReplacedData = SharedValues.GetSharedFragmentStruct(FTestSharedFragment_Int::StaticStruct()).GetPtr<FTestSharedFragment_Int>();
		AITEST_NOT_NULL("Replaced shared data accessible", ReplacedData);
		AITEST_EQUAL("Replaced value is 42", ReplacedData->Value, 42);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSharedValues_Replace, "System.Mass.Coverage.SharedFragmentValues.Replace");

struct FSharedValues_DoesMatchComposition : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		FMassArchetypeSharedFragmentValues SharedValues;
		const FSharedStruct SharedInt = FSharedStruct::Make<FTestSharedFragment_Int>(1);
		SharedValues.Add(SharedInt);
		const FConstSharedStruct ConstSharedInt = FConstSharedStruct::Make<FTestConstSharedFragment_Int>(2);
		SharedValues.Add(ConstSharedInt);

		// Matching composition
		FMassArchetypeCompositionDescriptor MatchingDesc;
		MatchingDesc.Add<FTestSharedFragment_Int>();
		MatchingDesc.Add<FTestConstSharedFragment_Int>();

		AITEST_TRUE("Matches composition with same shared types", SharedValues.DoesMatchComposition(MatchingDesc));

		// Non-matching: missing a type
		FMassArchetypeCompositionDescriptor PartialDesc;
		PartialDesc.Add<FTestSharedFragment_Int>();
		// Missing FTestConstSharedFragment_Int

		AITEST_FALSE("Does not match composition with missing type", SharedValues.DoesMatchComposition(PartialDesc));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSharedValues_DoesMatchComposition, "System.Mass.Coverage.SharedFragmentValues.DoesMatchComposition");

struct FSharedValues_CreateCombined : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		// Create original shared values with one shared fragment
		FMassArchetypeSharedFragmentValues Original;
		const FConstSharedStruct ConstSharedInt = FConstSharedStruct::Make<FTestConstSharedFragment_Int>(10);
		Original.Add(ConstSharedInt);

		// Modification adds a new shared fragment
		FMassArchetypeSharedFragmentValues Modification;
		const FConstSharedStruct ConstSharedFloat = FConstSharedStruct::Make<FTestConstSharedFragment_Float>(3.14f);
		Modification.Add(ConstSharedFloat);

		// New composition includes both original and new types
		FMassElementBitSet NewComposition;
		NewComposition.Add(FTestConstSharedFragment_Int::StaticStruct());
		NewComposition.Add(FTestConstSharedFragment_Float::StaticStruct());

		FMassArchetypeSharedFragmentValues Combined = FMassArchetypeSharedFragmentValues::CreateCombined(
			Original, NewComposition, &Modification);

		// Verify combined has both fragments
		const FTestConstSharedFragment_Int* IntData = Combined.GetConstSharedFragmentStruct(
			FTestConstSharedFragment_Int::StaticStruct()).GetPtr<FTestConstSharedFragment_Int>();
		AITEST_NOT_NULL("Combined has original const shared int", IntData);
		AITEST_EQUAL("Original value preserved", IntData->Value, 10);

		const FTestConstSharedFragment_Float* FloatData = Combined.GetConstSharedFragmentStruct(
			FTestConstSharedFragment_Float::StaticStruct()).GetPtr<FTestConstSharedFragment_Float>();
		AITEST_NOT_NULL("Combined has added const shared float", FloatData);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSharedValues_CreateCombined, "System.Mass.Coverage.SharedFragmentValues.CreateCombined");

struct FSharedValues_CreateCombinedRemovalKeepsCanonicalOrder : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FConstSharedStruct AllValues[] =
			{
				FConstSharedStruct::Make<FTestConstSharedFragment_Int>(10),
				FConstSharedStruct::Make<FTestConstSharedFragment_Float>(3.14f),
				FConstSharedStruct::Make<FTestConstSharedFragment_Instanced>(),
			};
		constexpr int32 NumValues = UE_ARRAY_COUNT(AllValues);

		// Removal-only combine (no value modification), the path taken when a batch composition change
		// removes const shared fragments. CreateCombined strips values with RemoveAllSwap directly on the
		// arrays, so the result used to keep a swap-scrambled order (with bSorted still claiming sorted)
		// and the hash cache copied from Original. Chunks keyed that way violate the canonical type order
		// the per-archetype requirement index mapping assumes, misbinding shared fragment views.
		// Removing each type in turn guarantees at least one iteration forces the trailing value into the
		// removal hole regardless of the sort comparator's ordering of the test types.
		for (int32 RemovedIndex = 0; RemovedIndex < NumValues; ++RemovedIndex)
		{
			FMassArchetypeSharedFragmentValues Original;
			for (const FConstSharedStruct& Value : AllValues)
			{
				Original.Add(Value);
			}
			Original.Sort();

			// Prime the hash cache so a stale copy in the combined result is observable.
			const uint32 OriginalHash = GetTypeHash(Original);

			FMassElementBitSet NewComposition;
			FMassArchetypeSharedFragmentValues Expected;
			for (int32 Index = 0; Index < NumValues; ++Index)
			{
				if (Index != RemovedIndex)
				{
					NewComposition.Add(AllValues[Index].GetScriptStruct());
					Expected.Add(AllValues[Index]);
				}
			}
			Expected.Sort();

			const FMassArchetypeSharedFragmentValues Combined = FMassArchetypeSharedFragmentValues::CreateCombined(
				Original, NewComposition, /*SharedFragmentValuesModification*/nullptr);

			AITEST_EQUAL("Combined const shared count", Combined.GetConstSharedFragments().Num(), Expected.GetConstSharedFragments().Num());
			for (int32 Index = 0; Index < Expected.GetConstSharedFragments().Num(); ++Index)
			{
				AITEST_TRUE("Combined value types follow the canonical sorted order"
					, Combined.GetConstSharedFragments()[Index].GetScriptStruct() == Expected.GetConstSharedFragments()[Index].GetScriptStruct());
			}
			AITEST_EQUAL("Combined hash matches an equivalent freshly-built value set", GetTypeHash(Combined), GetTypeHash(Expected));
			AITEST_TRUE("Combined hash is not the stale cached hash of the pre-removal Original", GetTypeHash(Combined) != OriginalHash);
		}

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSharedValues_CreateCombinedRemovalKeepsCanonicalOrder, "System.Mass.Coverage.SharedFragmentValues.CreateCombinedRemovalKeepsCanonicalOrder");

struct FSharedValues_ResetLeavesSortedState : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		FMassArchetypeSharedFragmentValues SharedValues;
		SharedValues.Add(FSharedStruct::Make<FTestSharedFragment_Int>(10));
		SharedValues.Add(FConstSharedStruct::Make<FTestConstSharedFragment_Float>(3.14f));
		SharedValues.Sort();

		SharedValues.Reset();

		AITEST_TRUE("An emptied value set is sorted", SharedValues.IsSorted());
		// a reset set used to be flagged unsorted, so hashing it tripped CalculateHash's sortedness ensure; the value
		// it produced was right anyway, since the bail-out and an empty fold both yield 0
		AITEST_EQUAL("An emptied value set hashes as an empty one"
			, GetTypeHash(SharedValues), GetTypeHash(FMassArchetypeSharedFragmentValues()));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSharedValues_ResetLeavesSortedState, "System.Mass.Coverage.SharedFragmentValues.ResetLeavesSortedState");

struct FSharedValues_MutableSharedFragmentViews : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FSharedStruct SharedInt = FSharedStruct::Make<FTestSharedFragment_Int>(10);
		FMassArchetypeSharedFragmentValues SharedValues;
		SharedValues.Add(SharedInt);
		SharedValues.Add(FSharedStruct::Make<FTestSharedFragment_Float>(1.f));
		SharedValues.Sort();

		const FStructView ByType = SharedValues.FindMutableSharedFragmentView(FTestSharedFragment_Int::StaticStruct());
		AITEST_TRUE("A stored type is found", ByType.IsValid());
		AITEST_TRUE("The view addresses the stored instance", ByType.GetMemory() == SharedInt.GetMemory());
		ByType.Get<FTestSharedFragment_Int>().Value = 42;
		AITEST_EQUAL("Writing through the view reaches the shared instance", SharedInt.Get<FTestSharedFragment_Int>().Value, 42);

		AITEST_FALSE("A type that was never added is not found"
			, SharedValues.FindMutableSharedFragmentView(FTestSharedFragment_Array::StaticStruct()).IsValid());

		const int32 IntIndex = SharedValues.GetSharedFragments().IndexOfByPredicate(
			FStructTypeEqualOperator(FTestSharedFragment_Int::StaticStruct()));
		AITEST_TRUE("Index and type lookups address the same instance"
			, SharedValues.GetMutableSharedFragmentView(IntIndex).GetMemory() == ByType.GetMemory());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSharedValues_MutableSharedFragmentViews, "System.Mass.Coverage.SharedFragmentValues.MutableSharedFragmentViews");

} // UE::Mass::Test::Coverage

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
