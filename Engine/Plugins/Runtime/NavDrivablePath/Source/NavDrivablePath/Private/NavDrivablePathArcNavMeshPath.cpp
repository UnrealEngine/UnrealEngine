// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathArcNavMeshPath.h"
#include "Algo/Reverse.h"
#include "Containers/ArrayView.h"
#include "CoreGlobals.h"
#include "Detour/DetourNavMesh.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "Math/ColorList.h"
#include "Math/UnrealMathUtility.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathModule.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastQueryFilter.h"
#include "Templates/Function.h"
#include "UObject/Class.h"
#include "VisualLogger/VisualLoggerTypes.h"

namespace UE::NavDrivablePath
{
	const FNavPathType FArcNavMeshPath::Type(&FArcNavMeshPath::Super::Type);

	namespace
	{
#if ENABLE_DRAW_DEBUG || ENABLE_VISUAL_LOG
		/** Lifts the arc lines above the FNavMeshPath debug lines, which sit at PathOffset. */
		constexpr float DebugDrawOffsetScale = 1.5f;
#endif // ENABLE_DRAW_DEBUG || ENABLE_VISUAL_LOG
#if ENABLE_VISUAL_LOG
		constexpr uint16 VisualLogPathThickness = 3;
#endif // ENABLE_VISUAL_LOG

		/** Direction of the last segment with a length, else StartDirection: the default goal direction. */
		FVector GetLastSegmentDirection(const TArray<FNavPathPoint>& Points, const FVector& StartDirection)
		{
			for (int32 Index = Points.Num() - 1; Index > 0; --Index)
			{
				const FVector Segment = Points[Index].Location - Points[Index - 1].Location;
				if (Segment.SizeSquared2D() > UE_DOUBLE_SMALL_NUMBER)
				{
					return Segment.GetSafeNormal();
				}
			}

			return StartDirection;
		}

#if WITH_RECAST
		bool HasNavLinkPoint(const TArray<FNavPathPoint>& Points)
		{
			for (const FNavPathPoint& Point : Points)
			{
				if (FNavMeshNodeFlags(Point.Flags).IsNavLink())
				{
					return true;
				}
			}

			return false;
		}

		/** Rebuilds the free space of FreeSpacePolys from the navmesh, with each polygon's mean vertex height; a degenerate polygon is left out. */
		void BuildFreeSpaceForLift(const ARecastNavMesh* NavMesh
			, const TConstArrayView<NavNodeRef> FreeSpacePolys
			, FPolygonFreeSpace& OutFreeSpace
			, TArray<double>& OutPolyMeanZ)
		{
			TArray<FVector> Vertices;
			FPolygonFreeSpace::FPoly Poly;
			for (const NavNodeRef PolyRef : FreeSpacePolys)
			{
				Vertices.Reset();
				if (!NavMesh->GetPolyVerts(PolyRef, Vertices) || Vertices.IsEmpty())
				{
					continue;
				}

				FPolygonFreeSpace::BuildPoly(Vertices, Poly);
				if (Poly.HalfPlanes.Num() < Planar::MinPolygonVertexCount)
				{
					continue;
				}

				double MeanZ = 0.;
				for (const FVector& Vertex : Vertices)
				{
					MeanZ += Vertex.Z;
				}

				OutFreeSpace.AddPoly(MoveTemp(Poly), PolyRef);
				OutPolyMeanZ.Add(MeanZ / Vertices.Num());
			}
		}

		/**
		 * Inserts a point wherever a segment crosses a free-space polygon edge, so each segment stays on one polygon, however short: a
		 * polygon thinner than the tolerance gets its point too. An inserted point takes the primitive index of its segment's end; the two
		 * polygons sharing an edge report one crossing each, at one parameter, which is one point. Each segment's crossing search walks the
		 * grid buckets along it, about its length in buckets of MinTurnRadius size (400 by default).
		 */
		void InsertPolygonCrossings(const FPolygonFreeSpace& FreeSpace
			, const TConstArrayView<FVector2D> Points
			, const TConstArrayView<int32> PrimitiveIndices
			, TArray<FVector2D>& OutPoints
			, TArray<int32>& OutPrimitiveIndices)
		{
			OutPoints.Reset(Points.Num());
			OutPrimitiveIndices.Reset(Points.Num());
			if (Points.IsEmpty())
			{
				return;
			}

			OutPoints.Add(Points[0]);
			OutPrimitiveIndices.Add(PrimitiveIndices[0]);
			Planar::FBoundaryCrossings Crossings;
			for (int32 Index = 1; Index < Points.Num(); ++Index)
			{
				const FVector2D& A = Points[Index - 1];
				const FVector2D& B = Points[Index];
				Crossings.Reset();
				FreeSpace.AppendSegmentCrossings(A, B, Crossings);
				Crossings.Sort();
				double LastParameter = 0.;
				for (const double Parameter : Crossings)
				{
					if (Parameter > LastParameter + Planar::DuplicateCrossingEpsilon && Parameter < 1. - Planar::DuplicateCrossingEpsilon)
					{
						OutPoints.Add(FMath::Lerp(A, B, Parameter));
						OutPrimitiveIndices.Add(PrimitiveIndices[Index]);
						LastParameter = Parameter;
					}
				}

				OutPoints.Add(B);
				OutPrimitiveIndices.Add(PrimitiveIndices[Index]);
			}
		}

		/**
		 * Z, NodeRef and flags for each planar point from the free-space polygon the segment starting at it lies in, found through the same
		 * half-plane test the plan used; the last point takes the last segment's polygon. False when a point lies in none, which the plan's
		 * containment rules out.
		 */
		bool LiftPointsOntoNavMesh(const ARecastNavMesh* NavMesh
			, const FPolygonFreeSpace& FreeSpace
			, const TConstArrayView<double> PolyMeanZ
			, const TConstArrayView<FVector2D> Points
			, TArray<FNavPathPoint>& OutPoints)
		{
			OutPoints.Reset(Points.Num());
			// Within the tolerance of a shared edge both polygons hold the probe; the one that holds it with no tolerance wins, else the
			// current polygon stays, so the corridor enters each polygon once.
			auto PickPoly = [&FreeSpace](const int32 CurrentPolyIndex, const FVector2D& Probe)
			{
				const int32 StrictPolyIndex = FreeSpace.FindPolyContainingWithoutTolerance(Probe);
				if (StrictPolyIndex != INDEX_NONE)
				{
					return StrictPolyIndex;
				}

				const bool bStays = CurrentPolyIndex != INDEX_NONE && FreeSpace.IsPointInsidePoly(CurrentPolyIndex, Probe);
				return bStays ? CurrentPolyIndex : FreeSpace.FindPolyContaining(Probe);
			};

			int32 PolyIndex = INDEX_NONE;
			for (int32 Index = 0; Index < Points.Num(); ++Index)
			{
				const FVector2D& Point = Points[Index];
				// The midpoint of the segment starting at the point chooses its polygon, since a follower takes a segment's flags from its start
				// point, in UPathFollowingComponent::SetMoveSegment. A chord past the navmesh edge has its midpoint in no polygon, and the
				// point itself chooses.
				const int32 SegmentEnd = FMath::Min(Index + 1, Points.Num() - 1);
				const FVector2D Midpoint = (Points[SegmentEnd - 1] + Points[SegmentEnd]) * 0.5;
				const int32 MidpointPolyIndex = PickPoly(PolyIndex, Midpoint);
				PolyIndex = MidpointPolyIndex != INDEX_NONE ? MidpointPolyIndex : PickPoly(PolyIndex, Point);
				if (PolyIndex == INDEX_NONE)
				{
					return false;
				}

				// Only Z is taken from the navmesh, so a point within the tolerance of an edge is never moved sideways. The
				// polygon's mean height seeds the query, which keeps the seed where no detail triangle covers the point.
				const NavNodeRef PolyRef = FreeSpace.GetPolyNodeRef(PolyIndex);
				FVector OnPoly;
				FNavMeshNodeFlags Flags;
				if (!NavMesh->GetClosestPointOnPoly(PolyRef, FVector(Point, PolyMeanZ[PolyIndex]), OnPoly) || !NavMesh->GetPolyFlags(PolyRef, Flags))
				{
					return false;
				}

				OutPoints.Emplace(FVector(Point.X, Point.Y, OnPoly.Z), PolyRef, Flags.Pack());
			}

			return true;
		}


		/** Returns true when PolyRef names a ground polygon, no off-mesh link, that Filter accepts, as every polygon of a free space is. */
		bool IsPassableGroundPoly(const dtNavMesh* DetourMesh, const FRecastQueryFilter* Filter, const NavNodeRef PolyRef)
		{
			const dtMeshTile* Tile = nullptr;
			const dtPoly* Poly = nullptr;
			return DetourMesh != nullptr
				&& Filter != nullptr
				&& dtStatusSucceed(DetourMesh->getTileAndPolyByRef(PolyRef, &Tile, &Poly))
				&& Poly->getType() == DT_POLYTYPE_GROUND
				&& Filter->passFilter(PolyRef, Tile, Poly);
		}

		/** Returns true when an edge of the polygon PolyRef comes within Range of the segment A-B in XY. */
		bool IsPolyWithinRangeOfSegment(const ARecastNavMesh* NavMesh
			, const NavNodeRef PolyRef
			, const FVector2D& A
			, const FVector2D& B
			, const double Range)
		{
			TArray<FVector> Vertices;
			if (!NavMesh->GetPolyVerts(PolyRef, Vertices))
			{
				return false;
			}

			for (int32 Index = 0, Previous = Vertices.Num() - 1; Index < Vertices.Num(); Previous = Index++)
			{
				if (Planar::DistanceSegmentToSegment(A, B, FVector2D(Vertices[Previous]), FVector2D(Vertices[Index])) <= Range)
				{
					return true;
				}
			}

			return false;
		}

		/**
		 * Names the polygons outside the free space that a chain may pass through (CollectTraversedPolys): the ground polygons Filter
		 * accepts that come within RangeFromSegment of the segment between the two points in XY, at a height the agent can reach from
		 * the crossing. A null DetourMesh or Filter allows none.
		 */
		struct FPolyChainFallback
		{
			const dtNavMesh* DetourMesh = nullptr;
			const FRecastQueryFilter* Filter = nullptr;
			double RangeFromSegment = 0.;
		};

		/** Polygons a chain between two consecutive points' polygons may insert at most: enough to go around a vertex eight polygons share. */
		constexpr int32 MaxPolyChainLength = 4;

		/**
		 * Appends to OutCorridor the polygons strictly between From and To along the shortest chain of edge neighbors Accepts allows, at most
		 * MaxPolyChainLength of them, breadth-first over GetPolyNeighbors; false, appending nothing, when no chain that short exists.
		 */
		bool AppendPolyChainThrough(const ARecastNavMesh* NavMesh
			, const NavNodeRef From
			, const NavNodeRef To
			, const TFunctionRef<bool(NavNodeRef)> Accepts
			, TArray<NavNodeRef>& OutCorridor)
		{
			TArray<NavNodeRef> Visited;
			TArray<int32> ParentIndices;
			TArray<int32> Depths;
			Visited.Add(From);
			ParentIndices.Add(INDEX_NONE);
			Depths.Add(0);
			TArray<NavNodeRef> Neighbors;
			for (int32 Front = 0; Front < Visited.Num(); ++Front)
			{
				Neighbors.Reset();
				NavMesh->GetPolyNeighbors(Visited[Front], Neighbors);
				// Detour links two polygons along the part of their shared edge where both lie, within the agent's climb (findConnectingPolys),
				// which is where a crossing between the two normally lies; CollectTraversedPolys rejects one across a height jump.
				if (Neighbors.Contains(To))
				{
					// The chain runs from Front back to the polygon after From, so it is appended reversed and then turned around.
					const int32 First = OutCorridor.Num();
					for (int32 Index = Front; Index != 0; Index = ParentIndices[Index])
					{
						OutCorridor.Add(Visited[Index]);
					}

					Algo::Reverse(OutCorridor.GetData() + First, OutCorridor.Num() - First);
					return true;
				}

				if (Depths[Front] >= MaxPolyChainLength)
				{
					continue;
				}

				for (const NavNodeRef Neighbor : Neighbors)
				{
					if (!Visited.Contains(Neighbor) && Accepts(Neighbor))
					{
						Visited.Add(Neighbor);
						ParentIndices.Add(Front);
						Depths.Add(Depths[Front] + 1);
					}
				}
			}

			return false;
		}

		/**
		 * Appends to OutCorridor the polygons strictly between From and To (AppendPolyChainThrough), first among the free-space polygons
		 * the segment A-B crosses, which are the ones the points pass through, then among all the free-space polygons: two layers that
		 * touch in XY are joined on the navmesh around the touch, by polygons the points never cross. Last among the polygons
		 * IsFallbackPoly accepts, which lie outside the free space: one that kept its polygons on demand holds only those the path lies
		 * on or passes. False when no search finds a chain.
		 */
		bool AppendPolyChain(const ARecastNavMesh* NavMesh
			, const FPolygonFreeSpace& FreeSpace
			, const TFunctionRef<bool(NavNodeRef)> IsFallbackPoly
			, const NavNodeRef From
			, const NavNodeRef To
			, const FVector2D& A
			, const FVector2D& B
			, TArray<NavNodeRef>& OutCorridor)
		{
			// The free space holds polygons the query's filter accepted and no link polygons, which GetPolyNeighbors lists among the edge
			// neighbors, and IsFallbackPoly accepts no others; a chain through anything else would put a polygon the search could not use
			// into the corridor.
			const auto IsCrossedFreeSpacePoly = [&FreeSpace, &A, &B](const NavNodeRef PolyRef)
			{
				const int32 PolyIndex = FreeSpace.FindPolyIndex(PolyRef);
				return PolyIndex != INDEX_NONE && FreeSpace.DoesSegmentCrossPoly(PolyIndex, A, B);
			};

			const auto IsFreeSpacePoly = [&FreeSpace](const NavNodeRef PolyRef)
			{
				return FreeSpace.FindPolyIndex(PolyRef) != INDEX_NONE;
			};

			return AppendPolyChainThrough(NavMesh, From, To, IsCrossedFreeSpacePoly, OutCorridor)
				|| AppendPolyChainThrough(NavMesh, From, To, IsFreeSpacePoly, OutCorridor)
				|| AppendPolyChainThrough(NavMesh, From, To, IsFallbackPoly, OutCorridor);
		}

		/** The rise an agent can take between two polygons at a crossing: Detour's step height there plus its slope over the planar distance. */
		struct FWalkableRise
		{
			/** NavMesh is read by MaxRiseBetween and has to outlive this. */
			explicit FWalkableRise(const ARecastNavMesh* InNavMesh)
				: NavMesh(InNavMesh)
				, DefaultStepHeight(InNavMesh->GetAgentMaxStepHeight(ENavigationDataResolution::Default))
				, MaxSlopeTangent(FMath::Tan(FMath::DegreesToRadians(InNavMesh->AgentMaxSlope)))
			{
				// Each tile resolution has its own step height; the largest of them stands in where no tile can be read at a location.
				for (uint8 Resolution = 0; Resolution < static_cast<uint8>(ENavigationDataResolution::MAX); ++Resolution)
				{
					const float ResolutionStepHeight = InNavMesh->GetAgentMaxStepHeight(static_cast<ENavigationDataResolution>(Resolution));
					LargestStepHeight = FMath::Max(LargestStepHeight, static_cast<double>(ResolutionStepHeight));
				}
			}

			/**
			 * Returns the rise allowed from OnFromPoly to OnToPoly, a point on the polygon ToPolyRef. Detour links two polygons of one tile
			 * within the tile's step height and two polygons across a tile border within the Default resolution's (dtNavMesh::getWalkableClimb,
			 * set from that resolution when the navmesh is created); a crossing cannot tell a border from an inner edge, so the larger of the
			 * two is allowed.
			 */
			double MaxRiseBetween(const FVector& OnFromPoly, const FVector& OnToPoly, const NavNodeRef ToPolyRef) const
			{
				const double MaxStepHeight = FMath::Max(StepHeightOf(ToPolyRef), DefaultStepHeight);
				return FVector::Dist2D(OnFromPoly, OnToPoly) * MaxSlopeTangent + MaxStepHeight;
			}

		private:
			/** Returns the step height of the tile the polygon belongs to, or the largest of all resolutions when the tile cannot be read. */
			double StepHeightOf(const NavNodeRef PolyRef) const
			{
				// Detour decodes the polygon's tile from its ref; the navmesh keeps the resolution each tile was built at.
				const dtNavMesh* const DetourMesh = NavMesh->GetRecastMesh();
				const dtMeshTile* Tile = nullptr;
				const dtPoly* Poly = nullptr;
				ENavigationDataResolution Resolution = ENavigationDataResolution::Invalid;
				if (DetourMesh != nullptr && dtStatusSucceed(DetourMesh->getTileAndPolyByRef(PolyRef, &Tile, &Poly))
					&& NavMesh->GetNavmeshTileResolution(FNavTileRef(DetourMesh->getTileRef(Tile)), Resolution)
					&& static_cast<uint8>(Resolution) < static_cast<uint8>(ENavigationDataResolution::MAX))
				{
					return NavMesh->GetAgentMaxStepHeight(Resolution);
				}

				return LargestStepHeight;
			}

			const ARecastNavMesh* NavMesh = nullptr;
			double LargestStepHeight = 0.;
			double DefaultStepHeight = 0.;
			double MaxSlopeTangent = 0.;
		};

		/**
		 * Collects the polygons the points pass through, in order, each run once. Consecutive polygons that share no edge get the shortest
		 * chain of at most MaxPolyChainLength edge neighbors inserted (AppendPolyChain): among the polygons of FreeSpace when it holds a
		 * chain, else among the polygons Fallback allows. False when no chain exists, since a pair without a shared edge has no
		 * portal. The free space keeps two layers that touch in XY as connected (FPolygonFreeSpace::BuildAlongRoute), so a crossing
		 * between them gets the chain that joins them on the navmesh: polygons the points never cross, which the corridor may already
		 * hold elsewhere. False when, at a crossing between two polygons, the polygon entered lies higher or lower than the one left by
		 * more than FWalkableRise allows, as between two layers that touch in XY: the points would jump between them.
		 */
		bool CollectTraversedPolys(const ARecastNavMesh* NavMesh
			, const FPolygonFreeSpace& FreeSpace
			, const FPolyChainFallback& Fallback
			, const TArray<FNavPathPoint>& Points
			, TArray<NavNodeRef>& OutCorridor)
		{
			OutCorridor.Reset();
			const FWalkableRise Walkable(NavMesh);
			const FNavPathPoint* PreviousPoint = nullptr;
			for (const FNavPathPoint& Point : Points)
			{
				const FNavPathPoint* const From = PreviousPoint;
				PreviousPoint = &Point;
				if (!OutCorridor.IsEmpty() && OutCorridor.Last() == Point.NodeRef)
				{
					continue;
				}

				if (From)
				{
					// Two polygons can share an edge in XY at different heights, so the heights of the two at the crossing itself are tested: the
					// point can lie far into the polygon entered (a chain polygon the points never cross has no crossing point), as the previous
					// one can along the one left, and either distance would lend a jump at the edge its slope allowance.
					const NavNodeRef FromPolyRef = OutCorridor.Last();
					FVector OnFromPoly;
					FVector OnToPoly;
					if (!NavMesh->GetClosestPointOnPoly(FromPolyRef, FVector(Point.Location.X, Point.Location.Y, From->Location.Z), OnFromPoly)
						|| !NavMesh->GetClosestPointOnPoly(Point.NodeRef, FVector(OnFromPoly.X, OnFromPoly.Y, Point.Location.Z), OnToPoly))
					{
						return false;
					}

					const double Rise = FMath::Abs(OnToPoly.Z - OnFromPoly.Z);
					const double WalkableRise = Walkable.MaxRiseBetween(OnFromPoly, OnToPoly, Point.NodeRef);
					if (Rise > WalkableRise)
					{
						UE_LOGF(LogNavDrivablePath, Warning, "Arc path points cross from polygon %llu to %llu with a rise of %.0f where the agent "
							"can take %.0f", FromPolyRef, Point.NodeRef, Rise, WalkableRise);
						return false;
					}

					// A chain past the free space stays on the layer of the crossing: a polygon of it rises from the crossing by no more than
					// the agent can take, which a polygon of a layer stacked above or below does not.
					const FVector2D SegmentStart(From->Location);
					const FVector2D SegmentEnd(Point.Location);
					const auto IsFallbackPoly = [NavMesh, &Fallback, &Walkable, &OnFromPoly, &SegmentStart, &SegmentEnd](const NavNodeRef PolyRef)
					{
						FVector OnPoly;
						return IsPassableGroundPoly(Fallback.DetourMesh, Fallback.Filter, PolyRef)
							&& IsPolyWithinRangeOfSegment(NavMesh, PolyRef, SegmentStart, SegmentEnd, Fallback.RangeFromSegment)
							&& NavMesh->GetClosestPointOnPoly(PolyRef, OnFromPoly, OnPoly)
							&& FMath::Abs(OnPoly.Z - OnFromPoly.Z) <= Walkable.MaxRiseBetween(OnFromPoly, OnPoly, PolyRef);
					};

					if (!AppendPolyChain(NavMesh, FreeSpace, IsFallbackPoly, FromPolyRef, Point.NodeRef, SegmentStart, SegmentEnd, OutCorridor))
					{
						UE_LOGF(LogNavDrivablePath, Warning, "Arc path corridor polygons %llu and %llu share no edge "
							"and no chain of %d passable polygons joins them", FromPolyRef, Point.NodeRef, MaxPolyChainLength);
						return false;
					}
				}

				OutCorridor.Add(Point.NodeRef);
			}

			return true;
		}
#endif // WITH_RECAST
	}

	FArcNavMeshPath::FArcNavMeshPath()
	{
		PathType = FArcNavMeshPath::Type;
		// Detour's corridor can miss the straight segment between two visible points; the arcs then follow a bend that is not there.
		SetWantsRaycastStraightening(true);
	}

	const TCHAR* FArcNavMeshPath::GetArcPlanStateName(const EArcPlanState State)
	{
		switch (State)
		{
		case EArcPlanState::Planned:
			return TEXT("planned");
		case EArcPlanState::Failed:
			return TEXT("failed");
		default:
			return TEXT("pending");
		}
	}

	FColor FArcNavMeshPath::GetPrimitiveDebugColor(const EArcPathPrimitive PrimitiveType, const FColor& StraightColor)
	{
		switch (PrimitiveType)
		{
		case EArcPathPrimitive::TurnLeft:
			return FColor::Cyan;
		case EArcPathPrimitive::TurnRight:
			return FColor::Magenta;
		default:
			return StraightColor;
		}
	}

	FArcNavMeshPath::FDirectionArrowLines FArcNavMeshPath::GetDirectionArrowLines(const FVector& Start, const FVector& Direction)
	{
		const FVector UnitDirection = Direction.GetSafeNormal();
		FVector Up;
		FVector Right;
		UnitDirection.FindBestAxisVectors(Up, Right);
		const FVector Tip = Start + UnitDirection * DirectionArrowLengthUU;
		const FVector HeadBase = Tip - UnitDirection * DirectionArrowheadLengthUU;
		const FVector HalfWidthUp = Up * DirectionArrowheadHalfWidthUU;
		const FVector HalfWidthRight = Right * DirectionArrowheadHalfWidthUU;
		FDirectionArrowLines Lines;
		Lines.Add({Start, Tip});
		Lines.Add({Tip, HeadBase + HalfWidthUp + HalfWidthRight});
		Lines.Add({Tip, HeadBase + HalfWidthUp - HalfWidthRight});
		Lines.Add({Tip, HeadBase - HalfWidthUp + HalfWidthRight});
		Lines.Add({Tip, HeadBase - HalfWidthUp - HalfWidthRight});
		return Lines;
	}

	FArcNavMeshPathSharedPtr FArcNavMeshPath::CreateForQuery(FPathFindingQuery& InOutQuery
		, const FNavDrivablePathPlanParams& InPlanParams
		, const FVector& InStartDirection
		, const TOptional<FVector>& InGoalDirection)
	{
		const ANavigationData* const NavData = InOutQuery.NavData.Get();
		if (NavData == nullptr)
		{
			return nullptr;
		}

		// The path copies the query data now, so the filter the search will use has to be on the query already.
		InOutQuery.SetDefaultQueryFilterIfUnset();
		const FNavPathSharedPtr Shared = NavData->CreatePathInstance<FArcNavMeshPath>(InOutQuery);
		const TSharedPtr<FArcNavMeshPath, ESPMode::ThreadSafe> Path = StaticCastSharedPtr<FArcNavMeshPath>(Shared);
		Path->PlanParams = InPlanParams;
		Path->SetStartDirection(InStartDirection);
		Path->SetGoalDirection(InGoalDirection);
		InOutQuery.PathInstanceToFill = Shared;
		return Path;
	}

	FPathFindingResult FArcNavMeshPath::FindArcPathSync(UNavigationSystemV1* NavigationSystem
		, FPathFindingQuery Query
		, const FNavDrivablePathPlanParams& InPlanParams
		, const FVector& InStartDirection
		, const TOptional<FVector>& InGoalDirection
		, FPlanDebugGeometry* const OutDebugGeometry
		, const EPathFindingMode::Type Mode)
	{
		if (NavigationSystem == nullptr)
		{
			UE_LOGF(LogNavDrivablePath, Warning, "FindArcPathSync needs a navigation system; no search ran.");
			return FPathFindingResult(ENavigationQueryResult::Error);
		}

		if (!CreateForQuery(Query, InPlanParams, InStartDirection, InGoalDirection).IsValid())
		{
			return FPathFindingResult(ENavigationQueryResult::Error);
		}

		const FPathFindingResult Result = NavigationSystem->FindPathSync(Query, Mode);
		// The navigation data fills the instance the query carries, so the result's path is the created one.
		FArcNavMeshPath* const Path = Result.IsSuccessful() && Result.Path.IsValid() ? Result.Path->CastPath<FArcNavMeshPath>() : nullptr;
		if (Path != nullptr)
		{
			Path->PlanArcPath(OutDebugGeometry);
		}

		return Result;
	}

	bool FArcNavMeshPath::PlanArcPath(FPlanDebugGeometry* const OutDebugGeometry)
	{
		if (!IsInGameThread())
		{
			UE_LOGF(LogNavDrivablePath, Warning, "PlanArcPath runs on the game thread only; the plan was skipped.");
			return false;
		}

		if (ArcPlanState == EArcPlanState::Planned)
		{
			// A navmesh change invalidates the path with the arcs on it, which stay until a repath resets the plan; they are no plan to report.
			return IsValid();
		}

		ArcPlanState = EArcPlanState::Failed;
		PlanResult = FPlanResult();
		PrimitiveIndexPerPathPoint.Reset();
		PlannedStartDirection.Reset();
		PlannedGoalDirection.Reset();
#if WITH_RECAST
		const ARecastNavMesh* const NavMesh = Cast<ARecastNavMesh>(GetNavigationDataUsed());
		if (NavMesh == nullptr || !IsValid() || PathCorridor.IsEmpty())
		{
			return false;
		}

		// A crowd follower's query turns string pulling off (UCrowdFollowingComponent, SkipStringPulling), which leaves no points to plan on.
		if (!IsStringPulled())
		{
			UE_LOGF(LogNavDrivablePath, Warning, "Arc path on '%ls' is not string pulled; its corridor points are kept.", *NavMesh->GetName());
			return false;
		}

		// Links have no arc geometry.
		if (!CustomNavLinkIds.IsEmpty() || HasNavLinkPoint(PathPoints))
		{
			return false;
		}

		// The UPROPERTY clamp guards only the editor, so a C++ caller can pass zero, or a value so small that Tessellate's chord angle rounds
		// to nothing and an arc becomes one chord.
		if (!(PlanParams.TessellationTolerance >= FNavDrivablePathPlanParams::MinTessellationToleranceUU))
		{
			UE_LOGF(LogNavDrivablePath, Warning, "Arc path on '%ls' has TessellationTolerance %f under the floor of %f; the string-pulled points "
				"are kept.", *NavMesh->GetName(), PlanParams.TessellationTolerance, FNavDrivablePathPlanParams::MinTessellationToleranceUU);
			return false;
		}

		FDirectedLocation Start;
		Start.Location = PathPoints[0].Location;
		Start.Direction = StartDirection;
		FDirectedLocation Goal;
		Goal.Location = PathPoints.Last().Location;
		Goal.Direction = GetGoalDirection();
		PlannedStartDirection = Start.Direction;
		PlannedGoalDirection = Goal.Direction;
		const FPlanner Planner;
		if (!Planner.Plan(*NavMesh, *this, Start, Goal, PlanParams, PlanResult, OutDebugGeometry))
		{
			return false;
		}

		// A failure from here on keeps the attempt's counters and stage for inspection, and drops the length, which describes no path
		// (FNavDrivablePathPlanStats::PathLength).
		const auto FailAfterPlan = [this]()
		{
			PlanResult.Stats.PathLength = 0.f;
			return false;
		};

		FPolygonFreeSpace FreeSpace(PlanParams);
		TArray<double> PolyMeanZ;
		BuildFreeSpaceForLift(NavMesh, PlanResult.FreeSpacePolys, FreeSpace, PolyMeanZ);
		// A chord lies up to the tolerance inside its arc, toward the turn's center, so where an arc turns around a corner of the free space
		// it would leave it: such a chord is split until it stays inside, down to the containment tolerance, by which the planner lets an
		// arc leave a polygon. A point then leaves the polygons the plan used by about two of those at most, past the navmesh edge or not.
		const double MinChordTolerance = FMath::Max<double>(PlanParams.ContainmentTolerance, FNavDrivablePathPlanParams::MinTessellationToleranceUU);
		const auto StaysInside = [&FreeSpace](const FVector2D& A, const FVector2D& B) { return FreeSpace.ContainsSegment(A, B); };
		TArray<FVector2D> ArcPoints;
		TArray<int32> ArcPrimitiveIndices;
		PlanResult.ArcPath.Tessellate(PlanParams.TessellationTolerance, MinChordTolerance, StaysInside, ArcPoints, ArcPrimitiveIndices);
		TArray<FVector2D> Points2D;
		TArray<int32> PrimitiveIndices;
		InsertPolygonCrossings(FreeSpace, ArcPoints, ArcPrimitiveIndices, Points2D, PrimitiveIndices);
		if (Points2D.Num() < 2)
		{
			return FailAfterPlan();
		}

		TArray<FNavPathPoint> LiftedPoints;
		if (!LiftPointsOntoNavMesh(NavMesh, FreeSpace, PolyMeanZ, Points2D, LiftedPoints))
		{
			UE_LOGF(LogNavDrivablePath, Warning, "Arc path on '%ls' has a point outside its free space; the string-pulled points are kept."
				, *NavMesh->GetName());
			return FailAfterPlan();
		}

		// Keep the engine's end points, where the plan started and ended, with their flags.
		LiftedPoints[0] = PathPoints[0];
		LiftedPoints.Last() = PathPoints.Last();
		// The corridor lists the polygons the points pass through, which an arc may take outside the planned corridor; no
		// per-polygon costs come with them, so GetCostFromIndex reports 0 for a planned path.
		TArray<NavNodeRef> Corridor;
		// Only a free space that kept its polygons on demand can lack a polygon of a chain, and FPlanner::Plan runs the corner arcs on
		// one. The fallback reads the filter the plan read and stays within the range that free space keeps around its route.
		const FSharedConstNavQueryFilter QueryFilter = GetFilter().IsValid() ? GetFilter() : NavMesh->GetDefaultQueryFilter();
		FPolyChainFallback Fallback;
		if (PlanResult.Stats.Stage == ENavDrivablePathPlanStage::CornerArcs && PlanParams.HasCornerArcFreeSpace() && QueryFilter.IsValid())
		{
			Fallback.DetourMesh = NavMesh->GetRecastMesh();
			Fallback.Filter = static_cast<const FRecastQueryFilter*>(QueryFilter->GetImplementation());
			Fallback.RangeFromSegment = PlanParams.GetCornerArcFreeSpaceRange();
		}

		if (!CollectTraversedPolys(NavMesh, FreeSpace, Fallback, LiftedPoints, Corridor))
		{
			return FailAfterPlan();
		}

		PathPoints = MoveTemp(LiftedPoints);
		PrimitiveIndexPerPathPoint = MoveTemp(PrimitiveIndices);
		PathCorridor = MoveTemp(Corridor);
		PathCorridorCost.Reset();
		// GeneratePathCorridorEdges regenerates on the game thread only, so the string-pulled corridor's edges must not wait there for other threads.
		SetPathCorridorEdges({});
		OnPathCorridorUpdated();
		ArcPlanState = EArcPlanState::Planned;
		return true;
#else
		return false;
#endif // WITH_RECAST
	}

	void FArcNavMeshPath::ResetForRepath()
	{
		Super::ResetForRepath();
		PlanResult = FPlanResult();
		PrimitiveIndexPerPathPoint.Reset();
		PlannedStartDirection.Reset();
		PlannedGoalDirection.Reset();
		ArcPlanState = EArcPlanState::Pending;
	}

	FVector FArcNavMeshPath::GetGoalDirection() const
	{
		// A successful plan replaces the string-pulled points, so the fallback is kept from the plan rather than read from the points again.
		if (PlannedGoalDirection.IsSet())
		{
			return PlannedGoalDirection.GetValue();
		}

		return GoalDirection.IsSet() ? GoalDirection.GetValue() : GetLastSegmentDirection(PathPoints, StartDirection);
	}

	void FArcNavMeshPath::SetStartDirection(const FVector& InStartDirection)
	{
		const FVector UnitDirection = InStartDirection.GetSafeNormal();
		if (UnitDirection.IsZero())
		{
			UE_LOGF(LogNavDrivablePath, Warning, "Arc path start direction has no length; the previous direction is kept.");
			return;
		}

		StartDirection = UnitDirection;
	}

	void FArcNavMeshPath::SetGoalDirection(const TOptional<FVector>& InGoalDirection)
	{
		if (!InGoalDirection.IsSet())
		{
			GoalDirection.Reset();
			return;
		}

		const FVector UnitDirection = InGoalDirection.GetValue().GetSafeNormal();
		if (UnitDirection.IsZero())
		{
			UE_LOGF(LogNavDrivablePath, Warning, "Arc path goal direction has no length; the previous direction is kept.");
			return;
		}

		GoalDirection = UnitDirection;
	}

	void FArcNavMeshPath::DebugDraw(const ANavigationData* const NavData
		, const FColor PathColor
		, UCanvas* const Canvas
		, const bool bPersistent
		, const float LifeTime
		, const uint32 NextPathPointIndex) const
	{
		Super::DebugDraw(NavData, PathColor, Canvas, bPersistent, LifeTime, NextPathPointIndex);
#if ENABLE_DRAW_DEBUG
		// A caller that edited the points after the plan leaves them out of step with the primitive indices.
		if (!HasArcPath() || PrimitiveIndexPerPathPoint.Num() != PathPoints.Num())
		{
			return;
		}

		const UWorld* const World = NavData->GetWorld();
		const FVector Offset = NavigationDebugDrawing::PathOffset * DebugDrawOffsetScale;
		const TConstArrayView<FArcPath::FPrimitive> Primitives = PlanResult.ArcPath.Primitives;
		for (int32 Index = 1; Index < PathPoints.Num(); ++Index)
		{
			const FColor Color = GetPrimitiveDebugColor(Primitives[PrimitiveIndexPerPathPoint[Index]].Type, PathColor);
			DrawDebugLine(World, PathPoints[Index - 1].Location + Offset, PathPoints[Index].Location + Offset, Color, bPersistent, LifeTime, 0
				, NavigationDebugDrawing::PathLineThickness);
		}

		const auto DrawArrow = [World, bPersistent, LifeTime](const FVector& ArrowStart, const FVector& Direction)
		{
			for (const FDirectionArrowLine& Line : GetDirectionArrowLines(ArrowStart, Direction))
			{
				DrawDebugLine(World, Line.Start, Line.End, DirectionArrowColor, bPersistent, LifeTime, 0, NavigationDebugDrawing::PathLineThickness);
			}
		};

		DrawArrow(PathPoints[0].Location + Offset, GetStartDirection());
		DrawArrow(PathPoints.Last().Location + Offset, GetGoalDirection());
#endif // ENABLE_DRAW_DEBUG
	}

#if ENABLE_VISUAL_LOG
	void FArcNavMeshPath::DescribeSelfToVisLogWithCategory(FVisualLogEntry* const Snapshot
		, const FLogCategoryBase& LogCategory
		, const TOptional<FColor> Color) const
	{
		Super::DescribeSelfToVisLogWithCategory(Snapshot, LogCategory, Color);
		if (Snapshot == nullptr)
		{
			return;
		}

		const FNavDrivablePathPlanStats& Stats = PlanResult.Stats;
		Snapshot->AddText(FString::Printf(TEXT("Arc path %s: stage %s, %d primitives, %d solves, %d expansions, %d retries, %.2f ms")
			, GetArcPlanStateName(ArcPlanState)
			, *LexToString(Stats.Stage)
			, PlanResult.ArcPath.Primitives.Num(), Stats.NumSolves, Stats.NumExpansions, Stats.NumRetries
			, Stats.PlanTimeMicroseconds / MicrosecondsPerMillisecond)
			, LogCategory.GetCategoryName(), ELogVerbosity::Log);
		if (!HasArcPath() || PrimitiveIndexPerPathPoint.Num() != PathPoints.Num())
		{
			return;
		}

		// One path element per run of points on the same primitive, in that primitive's color.
		const FVector Offset = NavigationDebugDrawing::PathOffset * DebugDrawOffsetScale;
		const TConstArrayView<FArcPath::FPrimitive> Primitives = PlanResult.ArcPath.Primitives;
		int32 RunStart = 0;
		while (RunStart + 1 < PathPoints.Num())
		{
			const int32 PrimitiveIndex = PrimitiveIndexPerPathPoint[RunStart + 1];
			int32 RunEnd = RunStart + 1;
			while (RunEnd + 1 < PathPoints.Num() && PrimitiveIndexPerPathPoint[RunEnd + 1] == PrimitiveIndex)
			{
				++RunEnd;
			}

			FVisualLogShapeElement Element(EVisualLoggerShapeElement::Path);
			Element.Category = LogCategory.GetCategoryName();
			Element.Verbosity = ELogVerbosity::Verbose;
			Element.SetColor(GetPrimitiveDebugColor(Primitives[PrimitiveIndex].Type, Color.Get(FColorList::Green)));
			Element.Thickness = VisualLogPathThickness;
			for (int32 Index = RunStart; Index <= RunEnd; ++Index)
			{
				Element.Points.Add(PathPoints[Index].Location + Offset);
			}

			Snapshot->ElementsToDraw.Add(Element);
			RunStart = RunEnd;
		}
	}
#endif // ENABLE_VISUAL_LOG
}
