// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "ChaosTestHarness.h"

#include "TestVisitors.h"
#include "SharedOverlapTests.h"
#include "SharedRaycastTests.h"
#include "SharedSweepTests.h"
#include "SharedSelfQueryTests.h"

#include "LegacyAabbTree.h"

namespace Chaos::SpatialPartition
{
	TEST_CASE("LegacyDynamicAabbTree - Basic Queries", "[Chaos][LegacyDynamicAabbTree][spatial-partition]")
	{
		FLegacyAabbTree::FConfig Config{ .bDynamicTree = true, .MaxChildrenInLeaf = 8 };
		FLegacyAabbTree SpatialPartition(Config);
		SECTION("Overlap")
		{
			TestOverlapBuildBasic(SpatialPartition);
		}
		SECTION("Raycast")
		{
			TestRaycastBuildBasic(SpatialPartition);
		}
		SECTION("Sweep")
		{
			TestSweepBuildBasic(SpatialPartition);
		}
		SECTION("SelfQuery")
		{
			TestSelfQueryBuildBasic(SpatialPartition);
		}
	}

	// The overlapping leaves cache is only rebuilt when the tree changed since the last build.
	// Each section queries once to build the cache, changes the tree, then queries again.
	// "Insert" and "Update: Move To Another Leaf" fail on a cache left stale by the change, with one child per leaf: every object then has its own leaf.
	// The other sections check the results around the skip, but a stale cache would not change them:
	// the query falls back to a full traversal when the cache has no entry for the leaf, and tests the elements of the cached leaves otherwise.
	// Note: the cached query looks the object up by user data, so the objects must keep their user data equal to their insertion order.
	TEST_CASE("LegacyDynamicAabbTree - SelfQuery - Cache Invalidation", "[Chaos][LegacyDynamicAabbTree][spatial-partition]")
	{
		using FPair = FTestSelfQueryCollectorVisitor::FPair;

		const int32 MaxChildrenInLeaf = GENERATE(1, 8);
		const bool bSkipUnchangedOverlapCache = GENERATE(true, false);
		TGuardValue<bool> SkipUnchangedOverlapCacheGuard(FAABBTreeCVars::bSkipUnchangedOverlapCache, bSkipUnchangedOverlapCache);

		FLegacyAabbTree::FConfig Config{ .bDynamicTree = true, .MaxChildrenInLeaf = MaxChildrenInLeaf };
		FLegacyAabbTree SpatialPartition(Config);

		const auto SelfQuery = [&SpatialPartition]()
		{
			FTestSelfQueryCollectorVisitor Visitor;
			SpatialPartition.SelfQuery(Visitor);
			return Visitor.Results;
		};

		const FVec3 AabbSize(1);
		const FVec3 SeparatedSpacing(0.1f);
		const FVec3 OverlappingSpacing(-0.1f);

		SECTION("No Change")
		{
			TArray<FObjectData> Objects;
			BuildObjectList(Objects, 3, 1, 1, OverlappingSpacing, AabbSize);
			BuildFromObjects(SpatialPartition, Objects);

			const TArray<FPair> Expected
			{
				FPair(Objects[0].UserData, Objects[1].UserData),
				FPair(Objects[1].UserData, Objects[2].UserData),
			};
			CHECK(SelfQuery() == Expected);
			CHECK(SelfQuery() == Expected);
		}
		SECTION("Insert Into Empty Tree")
		{
			// The first query runs on a tree with no root, which builds nothing.
			CHECK(SelfQuery().IsEmpty());

			TArray<FObjectData> Objects;
			BuildObjectList(Objects, 3, 1, 1, OverlappingSpacing, AabbSize);
			BuildFromObjects(SpatialPartition, Objects);

			const TArray<FPair> Expected
			{
				FPair(Objects[0].UserData, Objects[1].UserData),
				FPair(Objects[1].UserData, Objects[2].UserData),
			};
			CHECK(SelfQuery() == Expected);
		}
		SECTION("Insert")
		{
			TArray<FObjectData> Objects;
			BuildObjectList(Objects, 5, 1, 1, SeparatedSpacing, AabbSize);
			BuildFromObjects(SpatialPartition, Objects);
			CHECK(SelfQuery().IsEmpty());

			// Add a new object that overlaps the last object.
			FObjectData NewObject;
			NewObject.UserData = Objects.Last().UserData + 1;
			NewObject.Aabb = Objects.Last().Aabb;
			InsertObject(SpatialPartition, NewObject);

			const TArray<FPair> Expected
			{
				FPair(Objects.Last().UserData, NewObject.UserData),
			};
			CHECK(SelfQuery() == Expected);
		}
		SECTION("Remove")
		{
			TArray<FObjectData> Objects;
			BuildObjectList(Objects, 5, 1, 1, SeparatedSpacing, AabbSize);
			// Make one object overlap the first 3 objects.
			Objects[3].Aabb = FAABB3(Objects[0].Aabb.Min(), Objects[2].Aabb.Max());
			// Make the last object overlap nothing.
			Objects[4].Aabb.MoveByVector(FVec3(10));
			BuildFromObjects(SpatialPartition, Objects);

			const TArray<FPair> ExpectedBefore
			{
				FPair(Objects[0].UserData, Objects[3].UserData),
				FPair(Objects[1].UserData, Objects[3].UserData),
				FPair(Objects[2].UserData, Objects[3].UserData),
			};
			CHECK(SelfQuery() == ExpectedBefore);

			// Remove object 0. This should only remove the pair (0, 3).
			RemoveObject(SpatialPartition, Objects[0]);

			const TArray<FPair> ExpectedAfter
			{
				FPair(Objects[1].UserData, Objects[3].UserData),
				FPair(Objects[2].UserData, Objects[3].UserData),
			};
			CHECK(SelfQuery() == ExpectedAfter);
		}
		SECTION("Update: Move To Another Leaf")
		{
			TArray<FObjectData> Objects;
			BuildObjectList(Objects, 5, 1, 1, SeparatedSpacing, AabbSize);
			BuildFromObjects(SpatialPartition, Objects);
			CHECK(SelfQuery().IsEmpty());

			// Move object 4 so it overlaps object 0.
			const FAABB3 InitialAabb = Objects[4].Aabb;
			Objects[4].Aabb = Objects[0].Aabb;
			Objects[4].Aabb.MoveByVector(FVec3(-0.25f, 0, 0));
			UpdateObject(SpatialPartition, Objects[4]);

			const TArray<FPair> Expected
			{
				FPair(Objects[0].UserData, Objects[4].UserData),
			};
			CHECK(SelfQuery() == Expected);

			// Move it back, which has to invalidate the cache built by the query above.
			Objects[4].Aabb = InitialAabb;
			UpdateObject(SpatialPartition, Objects[4]);
			CHECK(SelfQuery().IsEmpty());
		}
		SECTION("Update: Within Leaf Bounds")
		{
			TArray<FObjectData> Objects;
			BuildObjectList(Objects, 3, 1, 1, OverlappingSpacing, AabbSize);
			BuildFromObjects(SpatialPartition, Objects);

			const TArray<FPair> ExpectedBefore
			{
				FPair(Objects[0].UserData, Objects[1].UserData),
				FPair(Objects[1].UserData, Objects[2].UserData),
			};
			CHECK(SelfQuery() == ExpectedBefore);

			// Shrink the center object so it doesn't touch any neighbor. It stays in its leaf, which leaves the cache valid:
			// the leaves still overlap, and the query tests the object's new bounds against their elements.
			Objects[1].Aabb.ShrinkSymmetrically(FVec3(0.25f));
			UpdateObject(SpatialPartition, Objects[1]);
			CHECK(SelfQuery().IsEmpty());
		}
	}

	TEST_CASE("LegacyDynamicAabbTree - Overlap - Performance", "[Chaos][LegacyDynamicAabbTree][spatial-partition][!benchmark]")
	{
		int32 MaxChildrenInLeaf = GENERATE(1, 8);
		FLegacyAabbTree::FConfig Config{ .bDynamicTree = true, .MaxChildrenInLeaf = MaxChildrenInLeaf };
		FLegacyAabbTree SpatialPartition(Config);
		SECTION("Overlap: Empty")
		{
			TestOverlapPerformanceEmpty(SpatialPartition);
		}
		SECTION("Overlap: Basic")
		{
			TestOverlapPerformanceBasic(SpatialPartition, 15, 15, 15);
		}
	}

	TEST_CASE("LegacyDynamicAabbTree - Raycast - Performance", "[Chaos][LegacyDynamicAabbTree][spatial-partition][!benchmark]")
	{
		int32 MaxChildrenInLeaf = GENERATE(1, 8);
		FLegacyAabbTree::FConfig Config{ .bDynamicTree = true, .MaxChildrenInLeaf = MaxChildrenInLeaf };
		FLegacyAabbTree SpatialPartition(Config);
		SECTION("Raycast: Empty")
		{
			TestRaycastPerformanceEmpty(SpatialPartition);
		}
		SECTION("Raycast: Basic")
		{
			TestRaycastPerformanceBasic(SpatialPartition);
		}
		SECTION("Raycast: First Hit")
		{
			TestRaycastPerformanceFirstHit(SpatialPartition);
		}
	}

	TEST_CASE("LegacyDynamicAabbTree - Sweep - Performance", "[Chaos][LegacyDynamicAabbTree][spatial-partition][!benchmark]")
	{
		int32 MaxChildrenInLeaf = GENERATE(1, 8);
		FLegacyAabbTree::FConfig Config{ .bDynamicTree = true, .MaxChildrenInLeaf = MaxChildrenInLeaf };
		FLegacyAabbTree SpatialPartition(Config);
		SECTION("Sweep: Empty")
		{
			TestSweepPerformanceEmpty(SpatialPartition);
		}
		SECTION("Sweep: Basic")
		{
			TestSweepPerformanceBasic(SpatialPartition);
		}
		SECTION("Sweep: First Hit")
		{
			TestSweepPerformanceFirstHit(SpatialPartition);
		}
	}

	TEST_CASE("LegacyDynamicAabbTree - SelfQuery - Performance", "[Chaos][LegacyDynamicAabbTree][spatial-partition][!benchmark]")
	{
		int32 MaxChildrenInLeaf = GENERATE(1, 8);
		FLegacyAabbTree::FConfig Config{ .bDynamicTree = true, .MaxChildrenInLeaf = MaxChildrenInLeaf };
		FLegacyAabbTree SpatialPartition(Config);
		SECTION("Self Query: Empty")
		{
			TestSelfQueryPerformanceEmpty(SpatialPartition);
		}
		SECTION("Self Query: Basic")
		{
			TestSelfQueryPerformanceBasic(SpatialPartition, 15, 15, 15);
		}
	}
} // namespace Chaos::SpatialPartition
