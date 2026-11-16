// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AI/Navigation/NavigationTypes.h"
#include "AI/Navigation/NavQueryFilter.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Math/Box2D.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavDrivablePathTypes.h"
#include "Templates/Function.h"

#define UE_API NAVDRIVABLEPATH_API

class ARecastNavMesh;

namespace UE::NavDrivablePath
{
	/**
	 * Free space as a set of convex polygons in world XY, indexed by a sparse grid of buckets over their boxes. Every query answers
	 * within the tolerance given at construction, except past a vertex sharper than a bucket allows (FPoly::MiterFactor). Built and
	 * consumed within one synchronous call; it keeps no navmesh reference. The const queries mark scratch stamps, so one free space is
	 * queried from one thread at a time.
	 */
	struct FPolygonFreeSpace
	{
		/** Inline capacities match DT_VERTS_PER_POLYGON. */
		struct FPoly
		{
			TArray<FVector2D, TInlineAllocator<6>> Vertices2D;
			Planar::FHalfPlanes HalfPlanes;
			FBox2D Bounds = FBox2D(ForceInit);
			/** Angle between the vertex plane and the horizontal. */
			double SlopeInRadians = 0.;
			/** How far the half-planes expanded by a tolerance reach past the sharpest vertex, in tolerances: 1 / sin(half the interior angle). */
			double MiterFactor = 1.;
			/** Bounds grown by the reach of the tolerance past the vertices (MiterFactor), capped at one bucket; the box grid indexes this. */
			FBox2D ExpandedBounds = FBox2D(ForceInit);
		};

		/** Least bucket size of the box grid: a polygon is filed into (extent / bucket size)^2 buckets, and a bucket coordinate is an int32. */
		static constexpr double MinBucketSize = 1.;

		/**
		 * InBucketSize is the bucket size of the box grid, about the turning radius; one under MinBucketSize is raised to it with a warning.
		 * InTolerance is the containment slack of every query; bInKeepWalls keeps the walls BuildAlongRoute collects (GetWalls).
		 */
		UE_API FPolygonFreeSpace(double InBucketSize, double InTolerance, bool bInKeepWalls = false);

		/**
		 * The free space a plan with Params builds, and the one its points are lifted against: bucket size and tolerance from Params.
		 * With bBandFirstAttempt it keeps the walls for the band (GetWalls).
		 */
		UE_API explicit FPolygonFreeSpace(const FNavDrivablePathPlanParams& Params);

		/**
		 * Builds the planar data of a convex polygon from its world-space vertices. Zero-length edges get no half-plane, so a polygon
		 * with fewer than three distinct vertices ends with fewer than three.
		 */
		static UE_API void BuildPoly(TConstArrayView<FVector> Vertices, FPoly& OutPoly);

		/**
		 * Appends and indexes a built polygon; returns its index. NodeRef names the navmesh polygon it came from, when there is one.
		 * Drops the walls, which BuildAlongRoute collects after its last polygon.
		 */
		UE_API int32 AddPoly(FPoly&& InPoly, NavNodeRef NodeRef = INVALID_NAVNODEREF);

		UE_API int32 AddPoly(TConstArrayView<FVector> Vertices, NavNodeRef NodeRef = INVALID_NAVNODEREF);

		/** Drops every polygon and the walls; keeps the bucket size and the tolerance. */
		UE_API void Reset();

		int32 NumPolys() const
		{
			return Polys.Num();
		}

		const FPoly& GetPoly(const int32 PolyIndex) const
		{
			return Polys[PolyIndex];
		}

		double GetTolerance() const
		{
			return Tolerance;
		}

		double GetBucketSize() const
		{
			return BucketSize;
		}

		/** Returns the navmesh polygon the polygon came from; INVALID_NAVNODEREF when it was added without one. */
		NavNodeRef GetPolyNodeRef(const int32 PolyIndex) const
		{
			return PolyNodeRefs[PolyIndex];
		}

		/**
		 * Returns the index of the polygon added with NodeRef, the last one when several were; INDEX_NONE when none was. INVALID_NAVNODEREF is a
		 * ref like any other here: a hand-built mesh numbers its polygons from 0.
		 */
		UE_API int32 FindPolyIndex(NavNodeRef NodeRef) const;

		/** One ref per polygon, in polygon order. */
		TConstArrayView<NavNodeRef> GetPolyNodeRefs() const
		{
			return PolyNodeRefs;
		}

		/**
		 * The walls BuildAlongRoute collected: each kept polygon's edges minus its portal spans into kept polygons. Empty unless the
		 * free space keeps walls (bInKeepWalls or Params.bBandFirstAttempt).
		 */
		TConstArrayView<FWall> GetWalls() const
		{
			return Walls;
		}

		/** Index of a polygon that holds Point within the tolerance; INDEX_NONE when none does. */
		UE_API int32 FindPolyContaining(const FVector2D& Point) const;

		UE_API bool IsPointInsidePoly(int32 PolyIndex, const FVector2D& Point) const;

		/** Appends the parameters along A-B where the segment crosses an edge of a polygon filed in a bucket along it, unsorted. */
		UE_API void AppendSegmentCrossings(const FVector2D& A, const FVector2D& B, Planar::FBoundaryCrossings& InOutParameters) const;

		/** Returns true when the segment A-B crosses an edge of the polygon; false when it misses the polygon or lies inside it. */
		UE_API bool DoesSegmentCrossPoly(int32 PolyIndex, const FVector2D& A, const FVector2D& B) const;

		bool Contains(const FVector2D& Point) const
		{
			return FindPolyContaining(Point) != INDEX_NONE;
		}

		/** True when a polygon holds Point with no tolerance at all, for a probe that must stay clear of a wall it runs along. */
		bool ContainsWithoutTolerance(const FVector2D& Point) const
		{
			return FindPolyContainingWithoutTolerance(Point) != INDEX_NONE;
		}

		/** Index of a polygon that holds Point with no tolerance at all; INDEX_NONE when none does, as within the tolerance of an edge. */
		UE_API int32 FindPolyContainingWithoutTolerance(const FVector2D& Point) const;

		/** Every primitive lies inside the union of the polygons, each expanded by the tolerance; a gap under Planar::CoverageEpsilon is rounding. */
		UE_API bool IsArcPathInside(const FArcPath& Path) const;

		/** Returns true when the segment A-B lies inside the polygons within the tolerance, by the cover test IsArcPathInside uses. */
		UE_API bool ContainsSegment(const FVector2D& A, const FVector2D& B) const;

		/**
		 * Returns the free distance from Point along the unit Direction, at most MaxDistance: how far the ray stays inside the polygons, each
		 * expanded by the tolerance, measured to the edge that ended the run rather than to its expansion. The wall normal is set only when
		 * one edge ended the free run: not at the range, when Point lies outside, or when the ray left through a vertex.
		 */
		UE_API FProbeResult Probe(const FVector2D& Point, const FVector2D& Direction, double MaxDistance) const;

		/**
		 * Returns MinTurnRadius divided by the cosine of the steepest slope among the polygons under the path's box; MinTurnRadius
		 * itself, without a gather, when no polygon of the free space grows it by NegligibleRadiusGrowth.
		 */
		UE_API double GetSlopeCorrectedRadius(const FArcPath& Path, double MinTurnRadius) const;

		/**
		 * Keeps the seeds and, nearest the route first, every neighbor within RangeFromRoute of Route that overlaps no kept polygon in
		 * XY, so one navmesh layer is kept; two seeds that overlap in XY fail the build. GetPolyVertices returns false to skip a
		 * neighbor, or to fail the build for a seed; GetNeighborPortals appends the portal edges out of a polygon and returns false to
		 * fail the build. Collects the walls when the free space keeps them (GetWalls).
		 */
		UE_API bool BuildAlongRoute(TConstArrayView<NavNodeRef> Seeds
			, TConstArrayView<FVector2D> Route
			, double RangeFromRoute
			, TFunctionRef<bool(NavNodeRef, TArray<FVector>&)> GetPolyVertices
			, TFunctionRef<bool(NavNodeRef, TArray<FNavigationPortalEdge>&)> GetNeighborPortals);

		/**
		 * BuildAlongRoute over the navmesh: neighbors must pass Filter, which must be valid; off-mesh links and degenerate polygons are
		 * skipped, and a corridor polygon that is a link or overlaps another corridor polygon in XY fails the build. Game thread only:
		 * GetPolyNeighbors allocates a query elsewhere.
		 */
		UE_API bool BuildFromNavMesh(const ARecastNavMesh& NavMesh
			, TConstArrayView<NavNodeRef> Corridor
			, TConstArrayView<FVector2D> Route
			, double RangeFromRoute
			, const FSharedConstNavQueryFilter& Filter);

	private:
		using FPolyIndices = TArray<int32, TInlineAllocator<32>>;

		/** Indices of the polygons whose ExpandedBounds overlap Box, each once, in bucket order. */
		void GatherPolysOverlapping(const FBox2D& Box, FPolyIndices& OutIndices) const;

		/**
		 * Indices of the polygons filed in the buckets within the tolerance of the segment A-B, each once. A segment's bounding box holds
		 * its width times its height in buckets; the buckets along it number about its length in buckets.
		 */
		void GatherPolysAlongSegment(const FVector2D& A, const FVector2D& B, FPolyIndices& OutIndices) const;

		/** Starts a gather with a stamp value no polygon carries. */
		void StartGather() const;

		/** Appends the polygons filed in the buckets of BucketBox whose ExpandedBounds overlap OverlapBox, stamping each so none repeats. */
		void AppendUnstampedPolysInBuckets(const FBox2D& BucketBox, const FBox2D& OverlapBox, FPolyIndices& OutIndices) const;
		bool IsPointInsideAny(TConstArrayView<int32> PolyIndices, const FVector2D& Point) const;

		/** Indices of the polygons holding Point within the tolerance plus Slack, each once. */
		void FindPolysContaining(const FVector2D& Point, double Slack, FPolyIndices& OutIndices) const;

		/**
		 * Slack widens the point tests: a polygon whose interval starts within Planar::CoverageEpsilon of the frontier lies this far
		 * from the frontier point. InOutPreferredPoly is the polygon tried before any lookup, and on return the one that covered the
		 * primitive's end; a path's primitives chain through it.
		 */
		bool IsPrimitiveCovered(const FArcPath::FPrimitiveGeometry& Geometry, double Slack, int32& InOutPreferredPoly) const;

		TArray<FPoly> Polys;
		/** Parallel to Polys. */
		TArray<NavNodeRef> PolyNodeRefs;
		/** Maps each ref in PolyNodeRefs to its polygon index. */
		TMap<NavNodeRef, int32> PolyIndexByNodeRef;
		double BucketSize = 1.;
		double Tolerance = 0.;
		bool bKeepWalls = false;
		/** Steepest FPoly::SlopeInRadians held. */
		double MaxSlopeInRadians = 0.;
		TMap<FIntPoint, TArray<int32, TInlineAllocator<8>>> Buckets;
		TArray<FWall> Walls;
		/** One stamp per polygon; a query marks what it gathered instead of sorting. Queries on one free space run on one thread. */
		mutable TArray<uint32> Stamps;
		mutable uint32 StampValue = 0;
	};
}

#undef UE_API
