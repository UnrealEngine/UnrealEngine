// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavigationTypes.h"
#include "AI/Navigation/NavQueryFilter.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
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
	/** Lists a few polygons of a free space, as those at the point where a cover test broke. */
	using FKeptPolyIndices = TArray<int32, TInlineAllocator<8>>;

	/**
	 * Where a cover test of an arc path stands (FPolygonFreeSpace::ContinueArcPathCover): the primitive it is on, how far along it the
	 * cover reaches, and, after a failed test, the point where the cover broke.
	 */
	struct FArcPathCoverProgress
	{
		explicit FArcPathCoverProgress(const FArcPath& Path)
			: PrimitiveStart(Path.Start)
		{
		}

		int32 PrimitiveIndex = 0;
		/** Holds the state the primitive at PrimitiveIndex starts from. */
		FDirectedLocation2D PrimitiveStart;
		/** How far the cover reaches along that primitive: 0 at its start, 1 at its end. */
		double Frontier = 0.;
		/** Names the polygon tried first at the frontier; INDEX_NONE before the first. */
		int32 PreferredPoly = INDEX_NONE;
		/** Holds the point at the frontier once a test failed. */
		FVector2D GapPoint = FVector2D::ZeroVector;
		/** Holds the polygons that hold GapPoint within the tolerance once a test failed, when bCollectGapPolys asks for them. */
		FKeptPolyIndices GapPolys;
		/** Set to have a failed test write GapPolys; off, a failure costs no lookup. */
		bool bCollectGapPolys = false;
	};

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

		/**
		 * AddPoly when the polygon keeps to the layer of the polygons already held: it has an interior and overlaps none of them in XY by
		 * more than the tolerance. Returns its index, or INDEX_NONE when it is rejected and not added.
		 */
		UE_API int32 AddPolyOnKeptLayer(FPoly&& InPoly, NavNodeRef NodeRef);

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

		/**
		 * Continues the cover test of IsArcPathInside from InOutProgress, made for Path. True when the rest of the path is covered; false
		 * with InOutProgress at the point where the cover broke, from which a later call continues, as after polygons were added.
		 */
		UE_API bool ContinueArcPathCover(const FArcPath& Path, FArcPathCoverProgress& InOutProgress) const;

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
		/** Reads the buckets through GatherPolysOverlapping to find the kept polygons near a point or a primitive. */
		friend struct FOnDemandPolygonFreeSpace;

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
		 * primitive's end. InOutFrontier is the parameter the cover starts from, and on false the one where it broke.
		 */
		bool IsPrimitiveCovered(const FArcPath::FPrimitiveGeometry& Geometry, double Slack, int32& InOutPreferredPoly, double& InOutFrontier) const;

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

	/**
	 * Names the seeds and the two callbacks of FPolygonFreeSpace::BuildAlongRoute by reference only: keep the seeds and the callables
	 * alive past every use, since a TFunctionRef to a temporary lambda dangles once its full-expression ends.
	 */
	struct FPolygonSource
	{
		TConstArrayView<NavNodeRef> Seeds;
		TFunctionRef<bool(NavNodeRef, TArray<FVector>&)> GetPolyVertices;
		TFunctionRef<bool(NavNodeRef, TArray<FNavigationPortalEdge>&)> GetNeighborPortals;
	};

	/**
	 * Keeps the polygons of FPolygonFreeSpace::BuildAlongRoute only where a query reaches them. On one layer IsArcPathInside accepts no
	 * path the built space rejects, unless GetNeighborPortals would fail on a polygon never fetched; the slope reads only kept polygons.
	 * Const queries change mutable state: one thread, within the starting call; callbacks outlive queries.
	 */
	struct FOnDemandPolygonFreeSpace final
	{
		using FGetPolyVertices = TFunction<bool(NavNodeRef, TArray<FVector>&)>;
		using FGetNeighborPortals = TFunction<bool(NavNodeRef, TArray<FNavigationPortalEdge>&)>;

		/** Bucket size and tolerance as FPolygonFreeSpace(Params); keeps no walls. */
		UE_API explicit FOnDemandPolygonFreeSpace(const FNavDrivablePathPlanParams& Params);

		/**
		 * Drops what an earlier start kept and keeps the seeds; false, keeping nothing, as BuildAlongRoute fails on them: no seed, an empty
		 * route, a seed without vertices or an interior, or two seeds that overlap in XY. The callbacks are those of BuildAlongRoute, called
		 * again by later queries.
		 */
		UE_API bool StartAlongRoute(TConstArrayView<NavNodeRef> Seeds
			, TConstArrayView<FVector2D> Route
			, double RangeFromRoute
			, FGetPolyVertices InGetPolyVertices
			, FGetNeighborPortals InGetNeighborPortals);

		/**
		 * StartAlongRoute over the navmesh, with the polygon and neighbor rules of FPolygonFreeSpace::BuildFromNavMesh. The navmesh must
		 * outlive every query. Game thread only, the queries too; false with a warning elsewhere, and when Filter is not valid.
		 */
		UE_API bool StartFromNavMesh(const ARecastNavMesh& NavMesh
			, TConstArrayView<NavNodeRef> Corridor
			, TConstArrayView<FVector2D> Route
			, double RangeFromRoute
			, const FSharedConstNavQueryFilter& Filter);

		/**
		 * FPolygonFreeSpace::IsArcPathInside, keeping first, where the cover breaks, the polygons across the portals there by the rules of
		 * BuildAlongRoute (on stacked layers the first reached, not the nearest); when those keep none, it floods toward the break within
		 * the range from the route. False after a failed GetNeighborPortals.
		 */
		UE_API bool IsArcPathInside(const FArcPath& Path) const;

		/**
		 * Keeps the neighbors whose portals Path passes within the gap reach, so the kept polygons hold every polygon it lies on that
		 * BuildAlongRoute keeps, then returns FPolygonFreeSpace::GetSlopeCorrectedRadius over those under its box, without the unreached ones
		 * the built space has. Call it on the returned path; UnknownSlopeRadius after a failed GetNeighborPortals, and off the game thread for
		 * a space on a navmesh.
		 */
		UE_API double GetSlopeCorrectedRadius(const FArcPath& Path, double MinTurnRadius) const;

		/** The polygons kept so far; a later query may add to them. */
		const FPolygonFreeSpace& GetKeptPolygons() const
		{
			return Polygons;
		}

	private:
		/** Holds a portal out of a kept polygon, fetched when a search first ran from that polygon or a TryKeepToward flood reached it. */
		struct FFetchedPortal
		{
			NavNodeRef ToRef = INVALID_NAVNODEREF;
			FVector2D Left = FVector2D::ZeroVector;
			FVector2D Right = FVector2D::ZeroVector;
		};

		/** Drops what a start kept, its callbacks and its filter. */
		void Reset();

		/** Fetches the portals of a kept polygon on first use; false when GetNeighborPortals fails. */
		bool TryFetchPortals(int32 PolyIndex) const;

		/** Judges the polygon NodeRef names, once, and keeps it when BuildAlongRoute would; returns its index or INDEX_NONE. */
		int32 TryKeep(NavNodeRef NodeRef) const;

		/** Returns false with a warning off the game thread for a space started from a navmesh, whose callbacks read the navmesh. */
		bool IsQueryAllowed() const;

		/**
		 * Keeps the polygons across the unjudged portals of FromPolys, kept polygons, that the primitive Geometry passes within reach of
		 * (GetGapReach); then the same from each polygon kept, so the rest of the primitive finds them at once. True when one was kept.
		 * A portal counts with the length that the rounding of a Detour link can have cut from it.
		 */
		bool TryKeepAlongPrimitive(TConstArrayView<int32> FromPolys, const FArcPath::FPrimitiveGeometry& Geometry) const;

		/**
		 * Runs TryKeepAlongPrimitive on each primitive of Path, from the kept polygons that have an edge within the gap reach of it
		 * (FindKeptPolysWithAnEdgeWithinGapReach). A failed GetNeighborPortals sets bGetNeighborPortalsFailed.
		 */
		void KeepAlongPath(const FArcPath& Path) const;

		/**
		 * Keeps polygons through the portals nearest Point first, until one holds Point; true when one does, and when the flood ran out
		 * after it kept a polygon. False at once for a point past the range from the route, and after a flood that ran out until a polygon
		 * is kept.
		 */
		bool TryKeepToward(const FVector2D& Point) const;

		/** Writes the kept polygons that hold Point within the reach of a gap (GetGapReach). */
		void FindKeptPolysWithinGapReach(const FVector2D& Point, FKeptPolyIndices& OutPolys) const;

		/** Writes the kept polygons that have an edge within their gap reach (GetGapReach) of the primitive Geometry. */
		void FindKeptPolysWithAnEdgeWithinGapReach(const FArcPath::FPrimitiveGeometry& Geometry, FKeptPolyIndices& OutPolys) const;

		/**
		 * Writes, in index order, a set that holds every kept polygon whose box comes within its gap reach of Box: the ones the buckets
		 * of FPolygonFreeSpace give for Box, or all the kept polygons when a scan of them costs less than the bucket lookups.
		 */
		void GatherKeptPolysNear(const FBox2D& Box, FPolygonFreeSpace::FPolyIndices& OutPolys) const;

		/** Records the polygon just kept at PolyIndex: its portals are not fetched yet, and its gap reach may be the largest. */
		void TrackKeptPoly(int32 PolyIndex) const;

		/** How far from a kept polygon's edge a gap on it may lie: the tolerance past its sharpest vertex, twice, plus rounding. */
		double GetGapReach(const FPolygonFreeSpace::FPoly& Poly) const;

		mutable FPolygonFreeSpace Polygons;
		/** Portals of the kept polygons whose portals were fetched, contiguous per polygon. */
		mutable TArray<FFetchedPortal> Portals;
		/** Parallel to the kept polygons: the first of their portals in Portals, INDEX_NONE before the fetch. */
		mutable TArray<int32> FirstPortal;
		/** Parallel to FirstPortal: how many portals each kept polygon has. */
		mutable TArray<int32> NumPortals;
		/** Refs judged once, kept or not; a rejected ref is never fetched again. */
		mutable TSet<NavNodeRef> Visited;
		TArray<FVector2D> Route;
		TArray<FBox2D> RouteSegmentBounds;
		double RangeFromRoute = 0.;
		FGetPolyVertices GetPolyVertices;
		FGetNeighborPortals GetNeighborPortals;
		/** Holds the filter StartFromNavMesh's callbacks read; valid only for a space started from a navmesh. */
		FSharedConstNavQueryFilter NavMeshFilter;
		/** Set when GetNeighborPortals failed, which fails every later query, as it fails BuildAlongRoute. */
		mutable bool bGetNeighborPortalsFailed = false;
		/** Set once a query off the game thread logged its warning, so a plan's many queries log one. */
		mutable bool bWarnedOffGameThread = false;
		/** How many kept polygons TryKeepToward fetched the portals of, in polygon order. */
		mutable int32 NumPolysFetchedForFlood = 0;
		/** The number of kept polygons when TryKeepToward last ran out of portals; INDEX_NONE before. */
		mutable int32 NumPolysAtFloodEnd = INDEX_NONE;
		/** Holds the largest GetGapReach among the kept polygons. */
		mutable double MaxGapReach = 0.;
		/** Scratch of the two callbacks, kept to spare an allocation per call. */
		mutable TArray<FVector> VertexScratch;
		mutable TArray<FNavigationPortalEdge> PortalScratch;
	};
}

#undef UE_API
