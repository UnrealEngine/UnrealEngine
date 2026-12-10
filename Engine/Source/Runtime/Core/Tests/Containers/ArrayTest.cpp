// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Containers/Array.h"

#include "CoreTypes.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::ArrayTest
{
	/**
	 * Checks that ReserveWithSlack grows to the same capacity as Add would when growing from the same state.
	 *
	 * Capacities are compared against an Add-grown twin rather than hard-coded, because the growth policy
	 * differs under AGGRESSIVE_MEMORY_SAVING and allocation sizes are quantized per platform.
	 */
	template <typename AllocatorType>
	void CheckReserveWithSlackMatchesAddGrowth(int32 InitialNum, int32 ReserveNum)
	{
		TArray<int32, AllocatorType> Reserved;
		TArray<int32, AllocatorType> Added;
		for (int32 Index = 0; Index < InitialNum; ++Index)
		{
			Reserved.Add(Index);
			Added.Add(Index);
		}
		REQUIRE(Reserved.Max() == Added.Max());

		Reserved.ReserveWithSlack(ReserveNum);
		Added.AddUninitialized(ReserveNum - InitialNum);

		CHECK(Reserved.Max() >= ReserveNum);
		CHECK(Reserved.Max() == Added.Max());
		CHECK(Reserved.Num() == InitialNum);
		for (int32 Index = 0; Index < InitialNum; ++Index)
		{
			CHECK(Reserved[Index] == Index);
		}
	}
}

TEST_CASE_NAMED(FArrayReserveWithSlackTest, "System::Core::Containers::Array::ReserveWithSlack", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::ArrayTest;

	// Each section builds its own arrays: the automation adapter runs every section in sequence in one
	// pass of this body rather than re-running the body per section as Catch2 does.

	SECTION("Growing an empty array matches Add growth")
	{
		CheckReserveWithSlackMatchesAddGrowth<FDefaultAllocator>(/* InitialNum */ 0, /* ReserveNum */ 100);
	}

	SECTION("Growing a non-empty array matches Add growth and preserves elements")
	{
		CheckReserveWithSlackMatchesAddGrowth<FDefaultAllocator>(/* InitialNum */ 10, /* ReserveNum */ 100);
	}

	// TAlignedHeapAllocator does not support per-element alignment, so this covers the other CalculateSlackGrow overload.
	SECTION("Growing with an allocator without element alignment matches Add growth")
	{
		CheckReserveWithSlackMatchesAddGrowth<TAlignedHeapAllocator<>>(/* InitialNum */ 10, /* ReserveNum */ 100);
	}

	SECTION("Growing past inline storage matches Add growth")
	{
		CheckReserveWithSlackMatchesAddGrowth<TInlineAllocator<4>>(/* InitialNum */ 3, /* ReserveNum */ 20);
	}

	SECTION("Reserving within the current capacity does not reallocate")
	{
		TArray<int32> Array;
		Array.Reserve(64);
		const int32 OldMax = Array.Max();
		const int32* OldData = Array.GetData();

		Array.ReserveWithSlack(0);
		Array.ReserveWithSlack(OldMax);

		CHECK(Array.Max() == OldMax);
		CHECK(Array.GetData() == OldData);
	}
}

#endif // WITH_TESTS
