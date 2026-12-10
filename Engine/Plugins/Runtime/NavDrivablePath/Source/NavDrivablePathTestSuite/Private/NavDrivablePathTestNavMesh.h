// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavigationTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Box2D.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavDrivablePathTypes.h"

namespace UE::NavDrivablePath::Test
{
	struct FTestGrid;

	/** Stands in for ARecastNavMesh: a flat convex-polygon navmesh with portals along shared edges. Polygon indices are its NavNodeRefs. */
	struct FTestNavMesh
	{
		struct FPoly
		{
			TArray<FVector2D> Vertices2D;
			Planar::FHalfPlanes HalfPlanes;
			FBox2D Bounds = FBox2D(ForceInit);
			FVector2D Center = FVector2D::ZeroVector;
			TArray<int32> Portals;
		};

		struct FPortal
		{
			int32 PolyA = INDEX_NONE;
			int32 PolyB = INDEX_NONE;
			FVector2D EndA = FVector2D::ZeroVector;
			FVector2D EndB = FVector2D::ZeroVector;

			double GetLength() const
			{
				return FVector2D::Distance(EndA, EndB);
			}

			FVector2D GetMidpoint() const
			{
				return 0.5 * (EndA + EndB);
			}
		};

		/**
		 * A portal seen from the polygon it is crossed from: its ends by their turn from the travel direction, and the far polygon. The
		 * counterclockwise end is the driver's right under the planner's handedness, where a right turn from +X heads toward +Y.
		 */
		struct FOrientedPortal
		{
			FVector2D CounterClockwiseEnd = FVector2D::ZeroVector;
			FVector2D ClockwiseEnd = FVector2D::ZeroVector;
			int32 ToPoly = INDEX_NONE;
		};

		/** Accepts either winding. */
		int32 AddPoly(TConstArrayView<FVector2D> Vertices);
		int32 AddPortal(int32 PolyA, int32 PolyB, const FVector2D& EndA, const FVector2D& EndB);
		int32 GetOtherPoly(int32 PortalIndex, int32 PolyIndex) const;
		FOrientedPortal GetOrientedPortal(int32 PortalIndex, int32 FromPoly) const;

		/** Returns the first polygon holding Point within Tolerance, or INDEX_NONE off the mesh. */
		int32 FindPolyContaining(const FVector2D& Point, double Tolerance) const;

		/** Writes the polygon's vertices at Z = 0, as ARecastNavMesh::GetPolyVerts returns them. */
		void GetPolyVertices3D(int32 PolyIndex, TArray<FVector>& OutVertices) const;

		/** Returns the portal as ARecastNavMesh::GetEdgesForPathCorridor reports it when crossed from FromPoly. */
		FNavigationPortalEdge MakePortalEdge(int32 PortalIndex, int32 FromPoly) const;

		TArray<FPoly> Polys;
		TArray<FPortal> Portals;
	};

	/** Holds a polygon sequence and the portal crossed between each consecutive pair. */
	struct FTestCorridor
	{
		TArray<int32> Polys;
		TArray<int32> Portals;
	};

	/** Builds the rectangle cover of the grid's free cells, joined by portals along shared boundary intervals. */
	void BuildRectangleNavMesh(const FTestGrid& Grid, FTestNavMesh& OutMesh);

	/**
	 * Runs A* over the portal midpoints, ordered by the cost so far plus the midpoint's distance to Goal, so the corridor returned
	 * minimizes the midpoint route including its last leg; the cost kept per crossing omits that leg. Excluded portals are never crossed.
	 */
	bool FindCorridor(const FTestNavMesh& Mesh
		, const FVector2D& Start
		, const FVector2D& Goal
		, TConstArrayView<int32> ExcludedPortals
		, FTestCorridor& OutCorridor);

	/** Writes the string-pulled route from Start to Goal through the corridor's portals (the simple stupid funnel algorithm, Mononen 2010). */
	void StringPullCorridor(const FTestNavMesh& Mesh
		, const FTestCorridor& Corridor
		, const FVector2D& Start
		, const FVector2D& Goal
		, TArray<FVector2D>& OutRoute);

	/** Resets the free space and adds the given polygons of the mesh, every one flat. */
	void MakeFreeSpaceFromPolys(const FTestNavMesh& Mesh, TConstArrayView<int32> PolyIndices, FPolygonFreeSpace& InOutFreeSpace);

	/** Resets the free space and adds every polygon of the mesh. */
	void MakeFreeSpace(const FTestNavMesh& Mesh, FPolygonFreeSpace& InOutFreeSpace);

	/** Serves as the GetPolyVertices callback of a free space over the mesh: writes the polygon's vertices at Z = 0; always true. */
	bool GetMeshPolyVertices(const FTestNavMesh& Mesh, NavNodeRef NodeRef, TArray<FVector>& OutVertices);

	/** Serves as the GetNeighborPortals callback of a free space over the mesh: appends the portals out of the polygon; always true. */
	bool AppendMeshPolyPortals(const FTestNavMesh& Mesh, NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals);

	/** Runs FPolygonFreeSpace::BuildAlongRoute over the mesh's portal adjacency, as the navmesh planner builds its free space. */
	bool MakeFreeSpaceAlongRoute(const FTestNavMesh& Mesh
		, TConstArrayView<int32> Corridor
		, TConstArrayView<FVector2D> Route
		, double RangeInCells
		, FPolygonFreeSpace& InOutFreeSpace);

	/**
	 * Runs FOnDemandPolygonFreeSpace::StartAlongRoute over the mesh's portal adjacency, as MakeFreeSpaceAlongRoute builds; the mesh must
	 * outlive the free space's queries.
	 */
	bool StartFreeSpaceAlongRoute(const FTestNavMesh& Mesh
		, TConstArrayView<int32> Corridor
		, TConstArrayView<FVector2D> Route
		, double RangeInCells
		, FOnDemandPolygonFreeSpace& InOutFreeSpace);

	/** Containment slack when locating the polygon under a route end or a random draw; the funnel's distance under which two points are one. */
	constexpr double LocatePointTolerance = 1e-9;

	/** Distance between the samples IsPathInsideMesh tests. */
	constexpr double SampleStepInCells = 0.1;

	/** Containment slack of IsPathInsideMesh: the planner's tolerance plus the rounding of the arc samples. */
	constexpr double InsideTolerance = 1e-4;

	/** Every sample along the path lies in some polygon of the mesh. */
	bool IsPathInsideMesh(const FTestNavMesh& Mesh, const FArcPath& Path, double InSampleStepInCells, double Tolerance);

	/** Location and heading slack of IsContinuous at the start, which a path copies from Start. */
	constexpr double ContinuityStartTolerance = 1e-9;

	/** Location and heading slack of IsContinuous at the goal, which the primitives' rounding reaches. */
	constexpr double ContinuityGoalTolerance = 1e-6;

	/** The path starts at Start and ends at Goal, heading included. */
	inline bool IsContinuous(const FArcPath& Path, const FDirectedLocation2D& Start, const FDirectedLocation2D& Goal)
	{
		return Path.Start.Equals(Start, ContinuityStartTolerance, ContinuityStartTolerance)
			&& Path.GetEnd().Equals(Goal, ContinuityGoalTolerance, ContinuityGoalTolerance);
	}
}
