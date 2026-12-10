// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathPlanner.h"
#include "AI/Navigation/NavigationTypes.h"
#include "AI/Navigation/NavQueryFilter.h"
#include "Containers/AllowShrinking.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "NavDrivablePathBandFreeSpace.h"
#include "NavDrivablePathCornerArcPlanner.h"
#include "NavDrivablePathCorridorSearch.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathModule.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavDrivablePathStationLattice.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/RecastNavMesh.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Stats/Stats.h"

#include <type_traits>

DECLARE_STATS_GROUP(TEXT("NavDrivablePath"), STATGROUP_NavDrivablePath, STATCAT_Advanced);
DECLARE_CYCLE_STAT(TEXT("Plan"), STAT_NavDrivablePathPlan, STATGROUP_NavDrivablePath);
CSV_DEFINE_CATEGORY(NavDrivablePath, true);

namespace UE::NavDrivablePath
{
	namespace
	{
		constexpr double MicrosecondsPerSecond = 1.e6;
		constexpr double MillisecondsPerSecond = 1000.;

		/** Times one Plan call and logs when it runs past the warning threshold. */
		struct FPlanTimer
		{
			FPlanTimer(const FNavDrivablePathPlanParams& InParams, FNavDrivablePathPlanStats& InStats)
				: Params(InParams)
				, Stats(InStats)
				, StartTime(FPlatformTime::Seconds())
			{
			}

			~FPlanTimer()
			{
				const double Seconds = FPlatformTime::Seconds() - StartTime;
				Stats.PlanTimeMicroseconds = FMath::RoundToInt32(Seconds * MicrosecondsPerSecond);
				UE_CLOGF(Seconds > Params.PlanTimeWarningSeconds, LogNavDrivablePath, Warning
					, "Drivable path plan took %.2f ms (%d solves, %d of them in failed attempts, %d expansions in the last attempt, %d retries)"
					", above the %.2f ms warning threshold"
					, Seconds * MillisecondsPerSecond, Stats.NumPlanSolves(), Stats.NumFailedAttemptSolves, Stats.NumExpansions, Stats.NumRetries
					, Params.PlanTimeWarningSeconds * MillisecondsPerSecond);
			}

			const FNavDrivablePathPlanParams& Params;
			FNavDrivablePathPlanStats& Stats;
			const double StartTime;
		};

		/** Every Dubins solve divides by MinTurnRadius, and a probe past the free space reads its boundary as a wall; a rejection is logged. */
		bool AreParamsValid(const FNavDrivablePathPlanParams& Params)
		{
			const bool bValid = Params.MinTurnRadius > 0.f && Params.FreeSpaceRangeInRadii > Params.ProbeRangeInRadii;
			UE_CLOGF(!bValid, LogNavDrivablePath, Warning, "Drivable path plan rejected its parameters: MinTurnRadius %f must be "
				"positive and FreeSpaceRangeInRadii %f must exceed ProbeRangeInRadii %f"
				, Params.MinTurnRadius, Params.FreeSpaceRangeInRadii, Params.ProbeRangeInRadii);
			return bValid;
		}

		/** A repeated point would hide the corner at its vertex from the corner check and the station placement. */
		void AppendDistinctPoint(const FVector2D& Point, TArray<FVector2D>& InOutRoute)
		{
			if (InOutRoute.IsEmpty() || FVector2D::Distance(InOutRoute.Last(), Point) > UE_DOUBLE_SMALL_NUMBER)
			{
				InOutRoute.Add(Point);
			}
		}

		void ToRoute2D(const TArray<FNavPathPoint>& PathPoints, TArray<FVector2D>& OutRoute)
		{
			OutRoute.Reset(PathPoints.Num());
			for (const FNavPathPoint& Point : PathPoints)
			{
				AppendDistinctPoint(FVector2D(Point.Location), OutRoute);
			}
		}

		void FillDebugGeometry(const TConstArrayView<FVector2D> Route
			, const FPolygonFreeSpace& FreeSpace
			, const FStationLattice& Lattice
			, const FJunctionChain* const Chain
			, FPlanDebugGeometry& OutDebugGeometry)
		{
			OutDebugGeometry.Route = Route;
			OutDebugGeometry.FreeSpaceWalls = FreeSpace.GetWalls();
			OutDebugGeometry.Stations.Reset(Lattice.GetStations().Num());
			for (const FStation& Station : Lattice.GetStations())
			{
				OutDebugGeometry.Stations.Add(Station.CrossSection);
			}

			OutDebugGeometry.SampledJunctions.Reset(Lattice.GetJunctions().Num());
			for (const FJunction& Junction : Lattice.GetJunctions())
			{
				OutDebugGeometry.SampledJunctions.Add(Junction.Location);
			}

			OutDebugGeometry.Junctions.Reset(Chain != nullptr ? Chain->Junctions.Num() : 0);
			if (Chain != nullptr)
			{
				for (const FJunction& Junction : Chain->Junctions)
				{
					OutDebugGeometry.Junctions.Add(Junction.Location);
				}
			}
		}

		/** Holds what every attempt of one Plan call shares; the sparse attempt rebuilds it with its own params. */
		struct FAttemptInput
		{
			TConstArrayView<FVector2D> Route;
			const FDirectedLocation2D& Start;
			const FDirectedLocation2D& Goal;
			const FNavDrivablePathPlanParams& Params;
		};

		/** What one lattice attempt ended with: the lattice's own gates, plus the polygon check a band chain must pass. */
		enum class ELatticeAttemptResult : uint8
		{
			Planned,
			CornerRejected,
			NoChain,
			/** The band found a chain that the polygons rejected; the polygons plan the corridor next. */
			BandChainRejected,
		};

		/** Holds the front the sparse and the dense attempt on one free space emptied; unset for an attempt that did not run or proved nothing. */
		struct FEmptiedFronts
		{
			TOptional<FEmptiedFront> Sparse;
			TOptional<FEmptiedFront> Dense;
		};

		/**
		 * Runs one station lattice attempt on QuerySpace, the polygons or the band built from their walls; Polygons is recorded for the lift.
		 * Records the blocked location and, on success, the arc path and Stage; a failed attempt's solves go to NumFailedAttemptSolves.
		 * Counts no corner rejection. EarlierEmptiedFront goes to the lattice's Plan; OutEmptiedFront receives the front this search emptied.
		 */
		template <typename FreeSpaceType>
		ELatticeAttemptResult RunLatticeAttempt(const FPolygonFreeSpace& Polygons
			, const FreeSpaceType& QuerySpace
			, const FAttemptInput& Input
			, const ENavDrivablePathPlanStage Stage
			, const TOptional<FEmptiedFront>& EarlierEmptiedFront
			, TOptional<FEmptiedFront>& OutEmptiedFront
			, FPlanResult& OutResult
			, FPlanDebugGeometry* const OutDebugGeometry)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::LatticeAttempt);
			TStationLatticePlanner<FreeSpaceType> LatticePlanner(QuerySpace, Input.Params, OutResult.Stats);
			FJunctionChain Chain;
			ELatticeAttemptResult Result = ELatticeAttemptResult::NoChain;
			switch (LatticePlanner.Plan(Input.Route, Input.Start, Input.Goal, Chain, EarlierEmptiedFront))
			{
			case EStationLatticePlanResult::Planned:
				Result = ELatticeAttemptResult::Planned;
				break;
			case EStationLatticePlanResult::CornerRejected:
				Result = ELatticeAttemptResult::CornerRejected;
				break;
			default:
				break;
			}

			OutResult.Stats.NumFreeSpacePolys = Polygons.NumPolys();
			OutResult.FreeSpacePolys = Polygons.GetPolyNodeRefs();
			OutResult.BlockedLocation = LatticePlanner.GetBlockedLocation();
			OutEmptiedFront = LatticePlanner.GetEmptiedFront();
			if (Result == ELatticeAttemptResult::Planned)
			{
				OutResult.ArcPath.Primitives.Reset();
				for (const FArcPath& Word : Chain.Words)
				{
					OutResult.ArcPath.Append(Word);
				}

				// The polygons, which the lift reads, judge a band chain; FBandFreeSpace says how its loop can reach past them.
				if constexpr (!std::is_same_v<FreeSpaceType, FPolygonFreeSpace>)
				{
					if (!Polygons.IsArcPathInside(OutResult.ArcPath))
					{
						UE_LOGF(LogNavDrivablePath, Verbose, "A band chain leaves the polygons; the attempt fails.");
						++OutResult.Stats.NumRejectedBandChains;
						OutResult.ArcPath.Primitives.Reset();
						Result = ELatticeAttemptResult::BandChainRejected;
					}
				}
			}

			const bool bPlanned = Result == ELatticeAttemptResult::Planned;
			if (bPlanned)
			{
				OutResult.Stats.PathLength = static_cast<float>(OutResult.ArcPath.GetLength());
				OutResult.Stats.Stage = Stage;
			}
			else
			{
				OutResult.Stats.NumFailedAttemptSolves += OutResult.Stats.NumAttemptSolves();
			}

			if (OutDebugGeometry != nullptr)
			{
				FillDebugGeometry(Input.Route, Polygons, LatticePlanner.GetLattice(), bPlanned ? &Chain : nullptr, *OutDebugGeometry);
			}

			return Result;
		}

		/**
		 * Runs the sparse lattice first when the params ask for one (HasSparseLattice), then the dense lattice when the sparse one found no
		 * chain; a corner rejection or a rejected band chain ends with the sparse attempt. SparseStage and DenseStage name the two attempts.
		 * EarlierEmptiedFronts holds the fronts the same two attempts emptied on another free space of this route, each passed to the
		 * attempt of its own density; OutEmptiedFronts receives the fronts these two attempts emptied.
		 */
		template <typename FreeSpaceType>
		ELatticeAttemptResult RunLatticeAttempts(const FPolygonFreeSpace& Polygons
			, const FreeSpaceType& QuerySpace
			, const FAttemptInput& Input
			, const ENavDrivablePathPlanStage SparseStage
			, const ENavDrivablePathPlanStage DenseStage
			, const FEmptiedFronts& EarlierEmptiedFronts
			, FEmptiedFronts& OutEmptiedFronts
			, FPlanResult& OutResult
			, FPlanDebugGeometry* const OutDebugGeometry)
		{
			OutEmptiedFronts = FEmptiedFronts();
			if (Input.Params.HasSparseLattice())
			{
				const FNavDrivablePathPlanParams SparseParams = Input.Params.GetSparseParams();
				const FAttemptInput SparseInput{ Input.Route, Input.Start, Input.Goal, SparseParams };
				++OutResult.Stats.NumSparseAttempts;
				const ELatticeAttemptResult SparseResult = RunLatticeAttempt(Polygons, QuerySpace, SparseInput, SparseStage
					, EarlierEmptiedFronts.Sparse, OutEmptiedFronts.Sparse, OutResult, OutDebugGeometry);
				if (SparseResult != ELatticeAttemptResult::NoChain)
				{
					return SparseResult;
				}
			}

			return RunLatticeAttempt(Polygons, QuerySpace, Input, DenseStage, EarlierEmptiedFronts.Dense, OutEmptiedFronts.Dense, OutResult
				, OutDebugGeometry);
		}

		/**
		 * Runs the lattice attempts on the band first when the params ask for one, then on the polygons unless the band planned. The band's
		 * walls go to the stats and the debug geometry either way, and a route the corner check rejects on both counts one rejection.
		 */
		bool RunFreeSpaceAttempts(const FPolygonFreeSpace& Polygons
			, const FAttemptInput& Input
			, FPlanResult& OutResult
			, FPlanDebugGeometry* const OutDebugGeometry)
		{
			FBandFreeSpace Band(Polygons);
			const bool bBandBuilt = Input.Params.bBandFirstAttempt && Band.Build(Input.Route, Input.Params.GetFreeSpaceRange());
			UE_CLOGF(Input.Params.bBandFirstAttempt && !bBandBuilt, LogNavDrivablePath, Verbose
				, "The band free space could not be built: the polygons kept no walls, the free-space range is zero, or the boundary is degenerate;"
				" planning on the polygons.");
			ELatticeAttemptResult BandResult = ELatticeAttemptResult::NoChain;
			FEmptiedFronts BandEmptiedFronts;
			if (bBandBuilt)
			{
				BandResult = RunLatticeAttempts(Polygons, Band, Input, ENavDrivablePathPlanStage::SparseLatticeOnBand
					, ENavDrivablePathPlanStage::LatticeOnBand, FEmptiedFronts(), BandEmptiedFronts, OutResult, OutDebugGeometry);
			}

			ELatticeAttemptResult PolygonResult = ELatticeAttemptResult::NoChain;
			if (BandResult != ELatticeAttemptResult::Planned)
			{
				// Both free spaces place their stations along the same route, so the front a band attempt emptied leads the polygons' attempt
				// of the same density: a corridor blocked on both then costs the polygons one front's solves.
				FEmptiedFronts PolygonEmptiedFronts;
				PolygonResult = RunLatticeAttempts(Polygons, Polygons, Input, ENavDrivablePathPlanStage::SparseLatticeOnPolygons
					, ENavDrivablePathPlanStage::LatticeOnPolygons, BandEmptiedFronts, PolygonEmptiedFronts, OutResult, OutDebugGeometry);
			}

			// The same route corner can fail the check on both free spaces; the corridor counts one rejection.
			if (BandResult == ELatticeAttemptResult::CornerRejected || PolygonResult == ELatticeAttemptResult::CornerRejected)
			{
				++OutResult.Stats.NumCornerRejections;
			}

			OutResult.Stats.NumBandWalls = Band.NumWalls();
			if (OutDebugGeometry != nullptr)
			{
				OutDebugGeometry->BandWalls = Band.GetWalls();
			}

			return BandResult == ELatticeAttemptResult::Planned || PolygonResult == ELatticeAttemptResult::Planned;
		}

		/**
		 * Runs one corner-arc attempt on QuerySpace and records the path, Polygons (QuerySpace's, read after the plan) and the word searches
		 * as the solves; a failed attempt's solves go to NumFailedAttemptSolves. An on-demand free space keeps no walls for the debug geometry.
		 */
		template <typename FreeSpaceType>
		bool RunCornerArcAttempt(const FPolygonFreeSpace& Polygons
			, const FreeSpaceType& QuerySpace
			, const FAttemptInput& Input
			, FPlanResult& OutResult
			, FPlanDebugGeometry* const OutDebugGeometry)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::CornerArcAttempt);
			FCornerArcPlanner CornerArcPlanner(QuerySpace, Input.Params);
			FArcPath Path;
			const bool bPlanned = CornerArcPlanner.Plan(Input.Route, Input.Start, Input.Goal, Path);
			const FCornerArcPlanner::FStats& Stats = CornerArcPlanner.GetStats();
			if (!bPlanned)
			{
				OutResult.Stats.NumFailedAttemptSolves += Stats.NumSolves;
				return false;
			}

			OutResult.ArcPath = MoveTemp(Path);
			OutResult.FreeSpacePolys = Polygons.GetPolyNodeRefs();
			OutResult.BlockedLocation.Reset();
			OutResult.Stats.ResetAttemptCounters();
			OutResult.Stats.NumFreeSpacePolys = Polygons.NumPolys();
			OutResult.Stats.NumSolves = Stats.NumSolves;
			OutResult.Stats.PathLength = static_cast<float>(OutResult.ArcPath.GetLength());
			OutResult.Stats.Stage = ENavDrivablePathPlanStage::CornerArcs;
			if (OutDebugGeometry != nullptr)
			{
				OutDebugGeometry->ResetAttemptGeometry();
				OutDebugGeometry->Route = Input.Route;
				OutDebugGeometry->FreeSpaceWalls = Polygons.GetWalls();
			}

			return true;
		}

		/** Runs the corner-arc planner on Polygons first when bCornerArcsFirst asks for it, then the lattice planner's attempts. */
		bool RunPlannerAttempts(const FPolygonFreeSpace& Polygons
			, const bool bCornerArcsFirst
			, const FAttemptInput& Input
			, FPlanResult& OutResult
			, FPlanDebugGeometry* const OutDebugGeometry)
		{
			if (bCornerArcsFirst && RunCornerArcAttempt(Polygons, Polygons, Input, OutResult, OutDebugGeometry))
			{
				return true;
			}

			return RunFreeSpaceAttempts(Polygons, Input, OutResult, OutDebugGeometry);
		}

		/** An attempt whose corridor left no free space has nothing to report beyond its route. */
		void ClearAttemptRecord(const TConstArrayView<FVector2D> Route, FPlanResult& OutResult, FPlanDebugGeometry* const OutDebugGeometry)
		{
			OutResult.BlockedLocation.Reset();
			OutResult.FreeSpacePolys.Reset();
			OutResult.Stats.ResetAttemptCounters();
			if (OutDebugGeometry != nullptr)
			{
				OutDebugGeometry->ResetAttemptGeometry();
				OutDebugGeometry->Route = Route;
			}
		}
	}

	void FPlanner::RankPortalsToExclude(const TConstArrayView<FNavigationPortalEdge> Portals
		, const TOptional<FVector2D>& BlockedLocation
		, TArray<int32>& OutRankedPortals)
	{
		TArray<double> Keys;
		Keys.Reserve(Portals.Num());
		OutRankedPortals.Reset(Portals.Num());
		for (int32 Index = 0; Index < Portals.Num(); ++Index)
		{
			const FVector2D Left(Portals[Index].Left);
			const FVector2D Right(Portals[Index].Right);
			const double Width = FVector2D::Distance(Left, Right);
			Keys.Add(BlockedLocation.IsSet() ? Planar::DistancePointToSegment(BlockedLocation.GetValue(), Left, Right) : Width);
			OutRankedPortals.Add(Index);
		}

		OutRankedPortals.StableSort([&Keys](const int32 A, const int32 B) { return Keys[A] < Keys[B]; });
	}

	bool FPlanner::Plan(const ARecastNavMesh& NavMesh
		, const FNavMeshPath& CorridorPath
		, const FDirectedLocation& Start
		, const FDirectedLocation& Goal
		, const FNavDrivablePathPlanParams& Params
		, FPlanResult& OutResult
		, FPlanDebugGeometry* const OutDebugGeometry) const
	{
		SCOPE_CYCLE_COUNTER(STAT_NavDrivablePathPlan);
		CSV_SCOPED_TIMING_STAT(NavDrivablePath, Plan);
		TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::Plan);
		OutResult = FPlanResult();
		if (OutDebugGeometry != nullptr)
		{
			*OutDebugGeometry = FPlanDebugGeometry();
		}

		const FPlanTimer Timer(Params, OutResult.Stats);
		TArray<FVector2D> Route;
		ToRoute2D(CorridorPath.GetPathPoints(), Route);
		// A path that was not string pulled holds only its start and end points, which do not follow a bent corridor.
		if (!AreParamsValid(Params) || CorridorPath.PathCorridor.IsEmpty() || !CorridorPath.IsStringPulled() || Route.Num() < MinRoutePointCount)
		{
			return false;
		}

#if WITH_RECAST
		const FDirectedLocation2D Start2D = FDirectedLocation2D::FromDirectedLocation(Start);
		const FDirectedLocation2D Goal2D = FDirectedLocation2D::FromDirectedLocation(Goal);
		// A path copies its query's filter when it is created; one created before the query got a filter carries none.
		const FSharedConstNavQueryFilter Filter = CorridorPath.GetFilter().IsValid() ? CorridorPath.GetFilter() : NavMesh.GetDefaultQueryFilter();
		TArray<NavNodeRef> Corridor = CorridorPath.PathCorridor;
		const FNavLocation StartLocation(Start.Location, Corridor[0]);
		const FNavLocation GoalLocation(Goal.Location, Corridor.Last());
		TArray<FExcludedPortal> ExcludedPortals;
		TArray<FNavigationPortalEdge> Edges;
		TArray<int32> RankedPortals;
		TArray<FExcludedPortal> Candidates;
		TArray<FExcludedPortal> DroppedPortals;
		TArray<FNavPathPoint> RetryPoints;
		const bool bCornerArcsOnOwnFreeSpace = Params.HasCornerArcFreeSpace();
		for (int32 Retry = 0; ; ++Retry)
		{
			const FAttemptInput Input{ Route, Start2D, Goal2D, Params };
			// Counted before the corridor's first free space, the corner arcs' own or the lattice's, whichever is built.
			++OutResult.Stats.NumCorridorFreeSpaceBuilds;
			// The corner arcs get a free space of their own, narrower than the lattice's, that keeps only the polygons their chains reach,
			// so a corridor they plan pays for no free-space build.
			if (bCornerArcsOnOwnFreeSpace)
			{
				FOnDemandPolygonFreeSpace CornerArcFreeSpace(Params);
				bool bStarted = false;
				{
					TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::StartCornerArcFreeSpace);
					bStarted = CornerArcFreeSpace.StartFromNavMesh(NavMesh, Corridor, Route, Params.GetCornerArcFreeSpaceRange(), Filter);
				}

				if (bStarted && RunCornerArcAttempt(CornerArcFreeSpace.GetKeptPolygons(), CornerArcFreeSpace, Input, OutResult, OutDebugGeometry))
				{
					OutResult.PathCorridor = MoveTemp(Corridor);
					return true;
				}
			}

			FPolygonFreeSpace FreeSpace(Params);
			Candidates.Reset();
			bool bHasFreeSpace = false;
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::BuildFreeSpace);
				bHasFreeSpace = FreeSpace.BuildFromNavMesh(NavMesh, Corridor, Route, Params.GetFreeSpaceRange(), Filter);
			}

			if (bHasFreeSpace)
			{
				const bool bCornerArcsFirst = Params.bCornerArcFirstAttempt && !bCornerArcsOnOwnFreeSpace;
				if (RunPlannerAttempts(FreeSpace, bCornerArcsFirst, Input, OutResult, OutDebugGeometry))
				{
					OutResult.PathCorridor = MoveTemp(Corridor);
					return true;
				}

				// A one-polygon corridor has no edge, which ends the retries.
				Edges.Reset();
				NavMesh.GetEdgesForPathCorridor(&Corridor, &Edges);
				RankPortalsToExclude(Edges, OutResult.BlockedLocation, RankedPortals);
				for (int32 Rank = 0; Rank < RankedPortals.Num() && Candidates.Num() < MaxPortalCandidatesPerRetry; ++Rank)
				{
					const int32 Portal = RankedPortals[Rank];
					const FExcludedPortal Candidate{ Corridor[Portal], Edges[Portal].ToRef };
					if (!DroppedPortals.Contains(Candidate))
					{
						Candidates.Add(Candidate);
					}
				}
			}
			else
			{
				// A corridor through an off-mesh link, or one that overlaps itself in XY, has no free space; the next search avoids the
				// crossing into a link, and a corridor without one ends the retries.
				ClearAttemptRecord(Route, OutResult, OutDebugGeometry);
				FExcludedPortal LinkCrossing;
				if (FCorridorSearch::FindFirstLinkCrossing(&NavMesh, Corridor, LinkCrossing) && !DroppedPortals.Contains(LinkCrossing))
				{
					Candidates.Add(LinkCrossing);
				}
			}

			if (OutDebugGeometry != nullptr)
			{
				OutDebugGeometry->RejectedCorridors.Add(Corridor);
			}

			if (Retry >= Params.MaxRetries || Candidates.IsEmpty())
			{
				return false;
			}

			// Exclusions accumulate, so every retry searches a corridor unlike all the failed ones. A candidate can leave no corridor, such as
			// the only doorway to the goal; it stays dropped so later retries do not repeat its search, which stops at the filter's
			// MaxSearchNodes. A search that hit that cap might pass under a larger exclusion set, but it would cost that much again.
			TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::RetrySearch);
			bool bFoundCorridor = false;
			for (const FExcludedPortal& Candidate : Candidates)
			{
				ExcludedPortals.Add(Candidate);
				if (FCorridorSearch::FindCorridor(NavMesh, StartLocation, GoalLocation, ExcludedPortals, Filter, CorridorPath.GetQuerier(), Corridor))
				{
					bFoundCorridor = true;
					break;
				}

				ExcludedPortals.Pop(EAllowShrinking::No);
				DroppedPortals.Add(Candidate);
			}

			if (!bFoundCorridor)
			{
				return false;
			}

			++OutResult.Stats.NumRetries;
			// A negative height tolerance takes the navmesh's StraightPathDefaultHeightTolerance, as the engine's own path queries do.
			constexpr double NavMeshDefaultHeightTolerance = -1.;
			if (!NavMesh.FindStraightPath(Start.Location, Goal.Location, Corridor, NavMeshDefaultHeightTolerance, RetryPoints))
			{
				return false;
			}

			ToRoute2D(RetryPoints, Route);
			if (Route.Num() < MinRoutePointCount)
			{
				return false;
			}
		}
#else
		UE_LOGF(LogNavDrivablePath, Warning, "Drivable path plans need Recast navigation, which this build does not compile.");
		return false;
#endif // WITH_RECAST
	}

	bool FPlanner::Plan(const FPolygonFreeSpace& FreeSpace
		, const TConstArrayView<FVector2D> InRoute
		, const FDirectedLocation& Start
		, const FDirectedLocation& Goal
		, const FNavDrivablePathPlanParams& Params
		, FPlanResult& OutResult
		, FPlanDebugGeometry* const OutDebugGeometry
		, const FPolygonFreeSpace* const CornerArcFreeSpace) const
	{
		SCOPE_CYCLE_COUNTER(STAT_NavDrivablePathPlan);
		CSV_SCOPED_TIMING_STAT(NavDrivablePath, Plan);
		TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::Plan);
		// Copies the route before the resets: a caller that plans again may pass a view of the debug geometry's route.
		TArray<FVector2D> Route;
		Route.Reserve(InRoute.Num());
		for (const FVector2D& Point : InRoute)
		{
			AppendDistinctPoint(Point, Route);
		}

		OutResult = FPlanResult();
		if (OutDebugGeometry != nullptr)
		{
			*OutDebugGeometry = FPlanDebugGeometry();
		}

		const FPlanTimer Timer(Params, OutResult.Stats);
		if (!AreParamsValid(Params) || Route.Num() < MinRoutePointCount)
		{
			return false;
		}

		const FDirectedLocation2D Start2D = FDirectedLocation2D::FromDirectedLocation(Start);
		const FDirectedLocation2D Goal2D = FDirectedLocation2D::FromDirectedLocation(Goal);
		const FAttemptInput Input{ Route, Start2D, Goal2D, Params };
		// The same test as the navmesh overload's, so a caller that passes a free space the params would not build plans as that overload does.
		const bool bCornerArcsOnOwnFreeSpace = Params.HasCornerArcFreeSpace() && CornerArcFreeSpace != nullptr;
		const bool bPlanned = (bCornerArcsOnOwnFreeSpace
				&& RunCornerArcAttempt(*CornerArcFreeSpace, *CornerArcFreeSpace, Input, OutResult, OutDebugGeometry))
			|| RunPlannerAttempts(FreeSpace, Params.bCornerArcFirstAttempt && !bCornerArcsOnOwnFreeSpace, Input, OutResult, OutDebugGeometry);
		return bPlanned;
	}

	bool FPlanner::Plan(const FPolygonSource& Source
		, const TConstArrayView<FVector2D> InRoute
		, const FDirectedLocation& Start
		, const FDirectedLocation& Goal
		, const FNavDrivablePathPlanParams& Params
		, FPlanResult& OutResult
		, FPlanDebugGeometry* const OutDebugGeometry) const
	{
		SCOPE_CYCLE_COUNTER(STAT_NavDrivablePathPlan);
		CSV_SCOPED_TIMING_STAT(NavDrivablePath, Plan);
		TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::Plan);
		// Copies the seeds and the route before the resets: a caller that plans again may pass views of the result and the debug geometry.
		TArray<NavNodeRef> Seeds(Source.Seeds.GetData(), Source.Seeds.Num());
		TArray<FVector2D> Route;
		Route.Reserve(InRoute.Num());
		for (const FVector2D& Point : InRoute)
		{
			AppendDistinctPoint(Point, Route);
		}

		OutResult = FPlanResult();
		if (OutDebugGeometry != nullptr)
		{
			*OutDebugGeometry = FPlanDebugGeometry();
		}

		const FPlanTimer Timer(Params, OutResult.Stats);
		if (!AreParamsValid(Params) || Route.Num() < MinRoutePointCount)
		{
			return false;
		}

		if (Seeds.IsEmpty())
		{
			UE_LOGF(LogNavDrivablePath, Warning, "Drivable path plan rejected a polygon source without seeds.");
			return false;
		}

		const FDirectedLocation2D Start2D = FDirectedLocation2D::FromDirectedLocation(Start);
		const FDirectedLocation2D Goal2D = FDirectedLocation2D::FromDirectedLocation(Goal);
		const FAttemptInput Input{ Route, Start2D, Goal2D, Params };
		++OutResult.Stats.NumCorridorFreeSpaceBuilds;
		// Follows one corridor of the navmesh overload: the corner arcs on polygons kept on demand, the lattice's build only when they fail.
		const bool bCornerArcsOnOwnFreeSpace = Params.HasCornerArcFreeSpace();
		if (bCornerArcsOnOwnFreeSpace)
		{
			FOnDemandPolygonFreeSpace CornerArcFreeSpace(Params);
			// The free space lives within this call, so its callbacks may forward to the source's references.
			const bool bStarted = CornerArcFreeSpace.StartAlongRoute(Seeds, Route, Params.GetCornerArcFreeSpaceRange()
				, [&Source](const NavNodeRef NodeRef, TArray<FVector>& OutVertices)
				{
					return Source.GetPolyVertices(NodeRef, OutVertices);
				}
				, [&Source](const NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals)
				{
					return Source.GetNeighborPortals(NodeRef, OutPortals);
				});
			if (bStarted && RunCornerArcAttempt(CornerArcFreeSpace.GetKeptPolygons(), CornerArcFreeSpace, Input, OutResult, OutDebugGeometry))
			{
				OutResult.PathCorridor = MoveTemp(Seeds);
				return true;
			}
		}

		FPolygonFreeSpace FreeSpace(Params);
		bool bHasFreeSpace = false;
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::BuildFreeSpace);
			bHasFreeSpace = FreeSpace.BuildAlongRoute(Seeds, Route, Params.GetFreeSpaceRange(), Source.GetPolyVertices
				, Source.GetNeighborPortals);
		}

		if (!bHasFreeSpace)
		{
			ClearAttemptRecord(Route, OutResult, OutDebugGeometry);
			return false;
		}

		const bool bPlanned = RunPlannerAttempts(FreeSpace, Params.bCornerArcFirstAttempt && !bCornerArcsOnOwnFreeSpace, Input, OutResult
			, OutDebugGeometry);
		if (bPlanned)
		{
			OutResult.PathCorridor = MoveTemp(Seeds);
		}

		return bPlanned;
	}
}
