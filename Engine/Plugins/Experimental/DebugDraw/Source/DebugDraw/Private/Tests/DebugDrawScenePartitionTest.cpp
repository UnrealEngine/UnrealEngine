// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DebugDrawScenePartition.h"

#if WITH_TESTS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::DebugDraw::Private::Tests
{
	// int32 keys stand in for the FSceneInterface pointers the pools use; 0 plays the nullptr (scene-agnostic) role.
	using FIntRange = TKeyRange<int32>;
	using FIntRangeArray = TArray<FIntRange, TInlineAllocator<4>>;
	constexpr int32 NullKey = 0;

	struct FPartitioned
	{
		TArray<int32> Elements;
		FIntRangeArray Ranges;
	};

	FPartitioned Partition(const TConstArrayView<int32> Elements, const TConstArrayView<int32> Keys)
	{
		FPartitioned Result;
		PartitionByKey(Elements, Keys, NullKey, Result.Elements, Result.Ranges);
		return Result;
	}

	bool RangeIs(const FIntRange& Range, const int32 Key, const int32 Offset, const int32 Count)
	{
		return Range.Key == Key && Range.Offset == Offset && Range.Count == Count;
	}
}

TEST_CASE_NAMED(
	FDebugDrawScenePartitionEmptyTest,
	"Plugins::DebugDraw::ScenePartition::EmptyInputProducesNoRanges",
	"[DebugDraw]")
{
	using namespace UE::DebugDraw::Private::Tests;

	const FPartitioned Result = Partition({}, {});

	CHECK(Result.Elements.Num() == 0);
	CHECK(Result.Ranges.Num() == 0);
}

TEST_CASE_NAMED(
	FDebugDrawScenePartitionSingleKeyTest,
	"Plugins::DebugDraw::ScenePartition::SingleKeyIsOneRunInSubmissionOrder",
	"[DebugDraw]")
{
	using namespace UE::DebugDraw::Private::Tests;

	const int32 Elements[] = { 10, 11, 12, 13 };
	const int32 Keys[] = { 7, 7, 7, 7 };
	const FPartitioned Result = Partition(Elements, Keys);

	REQUIRE(Result.Ranges.Num() == 1);
	CHECK(RangeIs(Result.Ranges[0], 7, 0, 4));
	CHECK(Result.Elements == TArray<int32>({ 10, 11, 12, 13 }));
}

TEST_CASE_NAMED(
	FDebugDrawScenePartitionStableRunsTest,
	"Plugins::DebugDraw::ScenePartition::InterleavedKeysBecomeStableRunsInFirstSeenOrder",
	"[DebugDraw]")
{
	using namespace UE::DebugDraw::Private::Tests;

	const int32 Elements[] = { 1, 2, 3, 4, 5, 6 };
	const int32 Keys[] = { 5, 9, 5, 9, 9, 5 };
	const FPartitioned Result = Partition(Elements, Keys);

	REQUIRE(Result.Ranges.Num() == 2);
	CHECK(RangeIs(Result.Ranges[0], 5, 0, 3));
	CHECK(RangeIs(Result.Ranges[1], 9, 3, 3));
	CHECK(Result.Elements == TArray<int32>({ 1, 3, 6, 2, 4, 5 }));
}

TEST_CASE_NAMED(
	FDebugDrawScenePartitionNullKeyLeadsTest,
	"Plugins::DebugDraw::ScenePartition::NullKeyRunLeadsEvenWhenSubmittedLast",
	"[DebugDraw]")
{
	using namespace UE::DebugDraw::Private::Tests;

	const int32 Elements[] = { 1, 2, 3, 4, 5 };
	const int32 Keys[] = { 5, 9, NullKey, 5, NullKey };
	const FPartitioned Result = Partition(Elements, Keys);

	REQUIRE(Result.Ranges.Num() == 3);
	CHECK(RangeIs(Result.Ranges[0], NullKey, 0, 2));
	CHECK(RangeIs(Result.Ranges[1], 5, 2, 2));
	CHECK(RangeIs(Result.Ranges[2], 9, 4, 1));
	CHECK(Result.Elements == TArray<int32>({ 3, 5, 1, 4, 2 }));
}

TEST_CASE_NAMED(
	FDebugDrawScenePartitionUniformKeysTest,
	"Plugins::DebugDraw::ScenePartition::AreKeysUniform",
	"[DebugDraw]")
{
	using namespace UE::DebugDraw::Private;

	const int32 Uniform[] = { 3, 3, 3 };
	const int32 Mixed[] = { 3, 3, 4 };
	const int32 Single[] = { 8 };

	CHECK(AreKeysUniform(MakeConstArrayView(Uniform)));
	CHECK(!AreKeysUniform(MakeConstArrayView(Mixed)));
	CHECK(AreKeysUniform(MakeConstArrayView(Single)));
	CHECK(AreKeysUniform(TConstArrayView<int32>()));
}

#endif // WITH_TESTS
