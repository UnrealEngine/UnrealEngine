// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"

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

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
