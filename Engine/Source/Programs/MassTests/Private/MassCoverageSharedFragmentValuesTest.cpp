// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "StructUtils/SharedStruct.h"
#include "StructUtils/StructUtilsTypes.h"
#include "StructUtils/StructView.h"
#include "Tests/EnsureScope.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::SharedFragmentValues::Replace", "[Mass][Coverage][SharedFragmentValues]")
{
	REQUIRE(EntityManager);

	FMassArchetypeSharedFragmentValues SharedValues;
	const FSharedStruct OriginalShared = FSharedStruct::Make<FTestSharedFragment_Int>(10);
	SharedValues.Add(OriginalShared);

	// Verify original value
	const FTestSharedFragment_Int* Data = SharedValues.GetSharedFragmentStruct(FTestSharedFragment_Int::StaticStruct()).GetPtr<FTestSharedFragment_Int>();
	INFO("Original shared data accessible");
	REQUIRE(Data != nullptr);
	INFO("Original value is 10");
	CHECK(Data->Value == 10);

	// Replace with new value
	const FSharedStruct ReplacementShared = FSharedStruct::Make<FTestSharedFragment_Int>(42);
	SharedValues.ReplaceSharedFragments(MakeArrayView(&ReplacementShared, 1));

	// Verify replaced value
	const FTestSharedFragment_Int* ReplacedData = SharedValues.GetSharedFragmentStruct(FTestSharedFragment_Int::StaticStruct()).GetPtr<FTestSharedFragment_Int>();
	INFO("Replaced shared data accessible");
	REQUIRE(ReplacedData != nullptr);
	INFO("Replaced value is 42");
	CHECK(ReplacedData->Value == 42);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::SharedFragmentValues::DoesMatchComposition", "[Mass][Coverage][SharedFragmentValues]")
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

	INFO("Matches composition with same shared types");
	CHECK(SharedValues.DoesMatchComposition(MatchingDesc));

	// Non-matching: missing a type
	FMassArchetypeCompositionDescriptor PartialDesc;
	PartialDesc.Add<FTestSharedFragment_Int>();
	// Missing FTestConstSharedFragment_Int

	INFO("Does not match composition with missing type");
	CHECK_FALSE(SharedValues.DoesMatchComposition(PartialDesc));
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::SharedFragmentValues::CreateCombined", "[Mass][Coverage][SharedFragmentValues]")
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
	INFO("Combined has original const shared int");
	REQUIRE(IntData != nullptr);
	INFO("Original value preserved");
	CHECK(IntData->Value == 10);

	const FTestConstSharedFragment_Float* FloatData = Combined.GetConstSharedFragmentStruct(
		FTestConstSharedFragment_Float::StaticStruct()).GetPtr<FTestConstSharedFragment_Float>();
	INFO("Combined has added const shared float");
	CHECK(FloatData != nullptr);
}

TEST_CASE_METHOD(FMassLLTFixture, "Mass::Coverage::SharedFragmentValues::CreateCombinedRemovalKeepsCanonicalOrder"
	, "[Mass][Coverage][SharedFragmentValues]")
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

		INFO("Combined const shared count");
		REQUIRE(Combined.GetConstSharedFragments().Num() == Expected.GetConstSharedFragments().Num());
		for (int32 Index = 0; Index < Expected.GetConstSharedFragments().Num(); ++Index)
		{
			INFO("Combined value types follow the canonical sorted order");
			CHECK(Combined.GetConstSharedFragments()[Index].GetScriptStruct() == Expected.GetConstSharedFragments()[Index].GetScriptStruct());
		}
		INFO("Combined hash matches an equivalent freshly-built value set");
		CHECK(GetTypeHash(Combined) == GetTypeHash(Expected));
		INFO("Combined hash is not the stale cached hash of the pre-removal Original");
		CHECK(GetTypeHash(Combined) != OriginalHash);
	}
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::SharedFragmentValues::ResetLeavesSortedState", "[Mass][Coverage][SharedFragmentValues]")
{
	FMassArchetypeSharedFragmentValues SharedValues;
	SharedValues.Add(FSharedStruct::Make<FTestSharedFragment_Int>(10));
	SharedValues.Add(FConstSharedStruct::Make<FTestConstSharedFragment_Float>(3.14f));
	SharedValues.Sort();

	SharedValues.Reset();

	INFO("An emptied value set is sorted");
	CHECK(SharedValues.IsSorted());
	// a reset set used to be flagged unsorted, so hashing it tripped CalculateHash's sortedness ensure; the value
	// it produced was right anyway, since the bail-out and an empty fold both yield 0
	INFO("An emptied value set hashes as an empty one");
	CHECK(GetTypeHash(SharedValues) == GetTypeHash(FMassArchetypeSharedFragmentValues()));
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::SharedFragmentValues::MutableSharedFragmentViews", "[Mass][Coverage][SharedFragmentValues]")
{
	const FSharedStruct SharedInt = FSharedStruct::Make<FTestSharedFragment_Int>(10);
	FMassArchetypeSharedFragmentValues SharedValues;
	SharedValues.Add(SharedInt);
	SharedValues.Add(FSharedStruct::Make<FTestSharedFragment_Float>(1.f));
	SharedValues.Sort();

	const FStructView ByType = SharedValues.FindMutableSharedFragmentView(FTestSharedFragment_Int::StaticStruct());
	INFO("A stored type is found");
	REQUIRE(ByType.IsValid());
	INFO("The view addresses the stored instance");
	CHECK(ByType.GetMemory() == SharedInt.GetMemory());
	ByType.Get<FTestSharedFragment_Int>().Value = 42;
	INFO("Writing through the view reaches the shared instance");
	CHECK(SharedInt.Get<FTestSharedFragment_Int>().Value == 42);

	INFO("A type that was never added is not found");
	CHECK_FALSE(SharedValues.FindMutableSharedFragmentView(FTestSharedFragment_Array::StaticStruct()).IsValid());

	const int32 IntIndex = SharedValues.GetSharedFragments().IndexOfByPredicate(
		FStructTypeEqualOperator(FTestSharedFragment_Int::StaticStruct()));
	INFO("The stored type has an index to look up by");
	REQUIRE(IntIndex != INDEX_NONE);
	INFO("Index and type lookups address the same instance");
	CHECK(SharedValues.GetMutableSharedFragmentView(IntIndex).GetMemory() == ByType.GetMemory());
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::SharedFragmentValues::SortOrderIsTotal", "[Mass][Coverage][SharedFragmentValues]")
{
	const FSharedStruct SharedInt = FSharedStruct::Make<FTestSharedFragment_Int>(10);
	const FSharedStruct SharedFloat = FSharedStruct::Make<FTestSharedFragment_Float>(1.f);
	const FStructTypeSortOperator SortOperator;

	INFO("A valid entry does not precede itself");
	CHECK_FALSE(SortOperator(SharedInt, SharedInt));
	INFO("A null entry does not precede itself");
	CHECK_FALSE(SortOperator(FSharedStruct(), FSharedStruct()));
	INFO("A null entry precedes a valid one");
	CHECK(SortOperator(FSharedStruct(), SharedInt));
	INFO("A valid entry does not precede a null one");
	CHECK_FALSE(SortOperator(SharedInt, FSharedStruct()));
	INFO("Two distinct types order strictly one way");
	CHECK(SortOperator(SharedInt, SharedFloat) != SortOperator(SharedFloat, SharedInt));

	// nulls cannot be added through Add, which checks validity, but FindFirstValid's lockstep walk relies on the operator gathering them at the front
	TArray<FSharedStruct> WithNulls = { FSharedStruct(), SharedInt, FSharedStruct(), SharedFloat };
	WithNulls.Sort(SortOperator);
	INFO("Sorting gathers the first null at the front");
	CHECK_FALSE(WithNulls[0].IsValid());
	INFO("Sorting gathers the second null at the front");
	CHECK_FALSE(WithNulls[1].IsValid());
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::SharedFragmentValues::HasSameInstances", "[Mass][Coverage][SharedFragmentValues]")
{
	const FSharedStruct SharedTen = FSharedStruct::Make<FTestSharedFragment_Int>(10);

	FMassArchetypeSharedFragmentValues A;
	A.Add(SharedTen);

	{
		FMassArchetypeSharedFragmentValues SameInstance;
		SameInstance.Add(SharedTen);
		INFO("Same instance is the same instance");
		CHECK(A.HasSameInstances(SameInstance));
		INFO("Same instance is also the same value");
		CHECK(A.HasSameValues(SameInstance));
		INFO("Same instance hashes equal");
		CHECK(A.IsEquivalent(SameInstance));
	}

	{
		// a separate allocation holding identical data - the case that makes HasSameValues unusable as an identity test
		FMassArchetypeSharedFragmentValues EqualValueOtherInstance;
		EqualValueOtherInstance.Add(FSharedStruct::Make<FTestSharedFragment_Int>(10));
		INFO("Distinct instance holding equal data is not the same instance");
		CHECK_FALSE(A.HasSameInstances(EqualValueOtherInstance));
		INFO("Distinct instance holding equal data is the same value");
		CHECK(A.HasSameValues(EqualValueOtherInstance));
	}

	{
		FMassArchetypeSharedFragmentValues DifferentValue;
		DifferentValue.Add(FSharedStruct::Make<FTestSharedFragment_Int>(11));
		INFO("Different value is not the same instance");
		CHECK_FALSE(A.HasSameInstances(DifferentValue));
		INFO("Different value is not the same value");
		CHECK_FALSE(A.HasSameValues(DifferentValue));
	}

	{
		FMassArchetypeSharedFragmentValues DifferentType;
		DifferentType.Add(FConstSharedStruct::Make<FTestConstSharedFragment_Int>(10));
		INFO("A different stored type is not the same instance");
		CHECK_FALSE(A.HasSameInstances(DifferentType));
	}

	{
		FMassArchetypeSharedFragmentValues Empty;
		INFO("An empty value set is not the same instance");
		CHECK_FALSE(A.HasSameInstances(Empty));
		INFO("An empty value set matches itself");
		CHECK(Empty.HasSameInstances(Empty));
	}

	{
		// insertion order is an implementation detail, the canonical sorted order is what the comparison walks
		const FSharedStruct SharedFloat = FSharedStruct::Make<FTestSharedFragment_Float>(1.f);
		FMassArchetypeSharedFragmentValues Forward;
		Forward.Add(SharedTen);
		Forward.Add(SharedFloat);
		FMassArchetypeSharedFragmentValues Reverse;
		Reverse.Add(SharedFloat);
		Reverse.Add(SharedTen);

		{
			// HasSameInstances' sortedness guard is a testableEnsureMsgf whose failure arm returns false
			FEnsureScope EnsureScope;
			INFO("Unsorted value sets are rejected rather than compared");
			CHECK_FALSE(Forward.HasSameInstances(Reverse));
		}

		Forward.Sort();
		Reverse.Sort();
		INFO("Insertion order does not affect instance identity");
		CHECK(Forward.HasSameInstances(Reverse));
	}
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
