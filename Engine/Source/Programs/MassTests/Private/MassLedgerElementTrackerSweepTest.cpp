// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTTypes.h"
#include "Mass/Element.h"
#include "Misc/ScopeExit.h"

#include "TestHarness.h"
#include "Tests/EnsureScope.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

/**
 * FElementBitSet::OnTypeRegistered's classification repair, driven directly:
 * rebinding an index to a differently classified type clears the incumbent category before re-adding, so the tables stay single-valued.
 * A scope-exit restore rebinds the index's real classification whichever way the test ends.
 */
TEST_CASE("Mass::ModuleElementLedger::ElementClassificationRepairOnReclassifiedRevival", "[Mass][ModuleElementLedger]")
{
	using UE::Mass::FElementBitSet;
	using UE::Mass::EElementType;

	const UScriptStruct* FragmentType = FTestFragment_Float::StaticStruct();
	const UScriptStruct* TagType = FTestTag_A::StaticStruct();
	const int32 Index = FMassFragmentBitSet::GetTypeIndex<FTestFragment_Float>();
	INFO("The fragment is expected to receive a valid element index");
	REQUIRE(Index != INDEX_NONE);
	FElementBitSet::OnTypeRegistered(FragmentType, Index);
	INFO("The index starts classified as a fragment");
	REQUIRE(FElementBitSet::GetTypeBitArray(EElementType::Fragment).IsBitSet(Index));

	// a failed assertion below must not leave a real fragment index reclassified process-wide
	ON_SCOPE_EXIT
	{
		// the restore is itself a reclassification, which raises the same ensure
		FReArmedEnsureScope ExpectedReclassificationEnsure(EnsureMessageContains(TEXT("changed the type's classification")));
		FElementBitSet::OnTypeRegistered(FragmentType, Index);
		INFO("The restoring rebind is expected to be reported once");
		CHECK(ExpectedReclassificationEnsure.GetCount() == 1);
	};

	// the revival gate's measure agrees before anything is mutated
	INFO("The gate accepts the index's own type");
	CHECK(FElementBitSet::IsClassificationConsistent(FragmentType, Index));
	INFO("The gate refuses a reclassifying rebind");
	CHECK_FALSE(FElementBitSet::IsClassificationConsistent(TagType, Index));

	{
		FReArmedEnsureScope ExpectedReclassificationEnsure(EnsureMessageContains(TEXT("changed the type's classification")));
		FElementBitSet::OnTypeRegistered(TagType, Index);
		INFO("The reclassifying rebind is expected to be reported once");
		CHECK(ExpectedReclassificationEnsure.GetCount() == 1);
	}
	INFO("The rebind classifies the index as a tag");
	CHECK(FElementBitSet::GetTypeBitArray(EElementType::Tag).IsBitSet(Index));
	INFO("The rebind clears the fragment classification");
	CHECK_FALSE(FElementBitSet::GetTypeBitArray(EElementType::Fragment).IsBitSet(Index));
	INFO("The index stays in the fragments-and-tags aggregate");
	CHECK(FElementBitSet::GetAllFragmentsAndTags().IsBitSet(Index));
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
