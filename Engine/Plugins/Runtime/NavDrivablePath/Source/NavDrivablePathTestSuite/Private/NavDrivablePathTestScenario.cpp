// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathTestScenario.h"
#include "AI/Navigation/NavigationTypes.h"
#include "Containers/AllowShrinking.h"
#include "Containers/Array.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathTestFragmentation.h"
#include "NavDrivablePathTestsCommon.h"

namespace UE::NavDrivablePath::Test
{
	void BuildScenarioMesh(const FTestMap& Map, const double ErodeRadiusInCells, const FFragmentParams* const Fragments, FTestScenario& OutScenario)
	{
		OutScenario = FTestScenario();
		OutScenario.Start = Map.Start;
		OutScenario.Goal = Map.Goal;
		const FTestGrid Eroded = ErodeRadiusInCells > 0. ? Map.Grid.MakeEroded(ErodeRadiusInCells) : Map.Grid;
		if (Fragments != nullptr)
		{
			BuildFragmentedNavMesh(Eroded, *Fragments, OutScenario.Mesh);
		}
		else
		{
			BuildRectangleNavMesh(Eroded, OutScenario.Mesh);
		}
	}

	bool TryFindScenarioRoute(FTestScenario& InOutScenario, const TConstArrayView<int32> ExcludedPortals)
	{
		InOutScenario.Route.Reset();
		if (!FindCorridor(InOutScenario.Mesh, InOutScenario.Start.Location, InOutScenario.Goal.Location, ExcludedPortals, InOutScenario.Corridor))
		{
			return false;
		}

		StringPullCorridor(InOutScenario.Mesh
			, InOutScenario.Corridor
			, InOutScenario.Start.Location
			, InOutScenario.Goal.Location
			, InOutScenario.Route);
		return true;
	}

	bool TryBuildScenario(const FTestMap& Map, const double ErodeRadiusInCells, const FFragmentParams* const Fragments, FTestScenario& OutScenario)
	{
		BuildScenarioMesh(Map, ErodeRadiusInCells, Fragments, OutScenario);
		return TryFindScenarioRoute(OutScenario);
	}

	FPlanOutcome PlanAlongRoute(const FTestScenario& Scenario, const FNavDrivablePathPlanParams& Params)
	{
		FPlanOutcome Outcome;
		FPolygonFreeSpace FreeSpace(Params);
		if (!MakeFreeSpaceAlongRoute(Scenario.Mesh, Scenario.Corridor.Polys, Scenario.Route, Params.GetFreeSpaceRange(), FreeSpace))
		{
			return Outcome;
		}

		// The navmesh overload gives the corner arcs a narrower free space of their own; the prebuilt overload takes it as an argument.
		FPolygonFreeSpace CornerArcFreeSpace(Params);
		const bool bHasCornerArcFreeSpace = Params.HasCornerArcFreeSpace()
			&& MakeFreeSpaceAlongRoute(Scenario.Mesh, Scenario.Corridor.Polys, Scenario.Route, Params.GetCornerArcFreeSpaceRange()
				, CornerArcFreeSpace);
		const FPlanner Planner;
		Outcome.bPlanned = Planner.Plan(FreeSpace
			, Scenario.Route
			, ToDirectedLocation(Scenario.Start)
			, ToDirectedLocation(Scenario.Goal)
			, Params
			, Outcome.Result
			, &Outcome.Debug
			, bHasCornerArcFreeSpace ? &CornerArcFreeSpace : nullptr);
		return Outcome;
	}

	FPlanOutcome PlanOnPolygonSource(const FTestScenario& Scenario, const FNavDrivablePathPlanParams& Params)
	{
		TArray<NavNodeRef> Seeds;
		for (const int32 PolyIndex : Scenario.Corridor.Polys)
		{
			Seeds.Add(static_cast<NavNodeRef>(PolyIndex));
		}

		const FTestNavMesh& Mesh = Scenario.Mesh;
		const auto GetPolyVertices = [&Mesh](const NavNodeRef NodeRef, TArray<FVector>& OutVertices)
		{
			return GetMeshPolyVertices(Mesh, NodeRef, OutVertices);
		};

		const auto GetNeighborPortals = [&Mesh](const NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals)
		{
			return AppendMeshPolyPortals(Mesh, NodeRef, OutPortals);
		};

		FPlanOutcome Outcome;
		const FPlanner Planner;
		Outcome.bPlanned = Planner.Plan(FPolygonSource{ Seeds, GetPolyVertices, GetNeighborPortals }
			, Scenario.Route
			, ToDirectedLocation(Scenario.Start)
			, ToDirectedLocation(Scenario.Goal)
			, Params
			, Outcome.Result
			, &Outcome.Debug);
		return Outcome;
	}

	void PlanWithRetries(const FTestScenario& Scenario, const FNavDrivablePathPlanParams& Params, FRetryPlanOutcome& OutOutcome)
	{
		PlanWithRetries(Scenario, Params, [&Params](const FTestScenario& Attempt)
		{
			return PlanAlongRoute(Attempt, Params);
		}, OutOutcome);
	}

	void PlanWithRetries(const FTestScenario& Scenario
		, const FNavDrivablePathPlanParams& Params
		, const TFunctionRef<FPlanOutcome(const FTestScenario& Attempt)> PlanAttempt
		, FRetryPlanOutcome& OutOutcome)
	{
		OutOutcome = FRetryPlanOutcome();
		FTestScenario Attempt = Scenario;
		for (int32 Retry = 0; ; ++Retry)
		{
			OutOutcome.Last = PlanAttempt(Attempt);
			OutOutcome.AttemptResults.Add(OutOutcome.Last.Result);
			OutOutcome.Corridor = Attempt.Corridor;
			OutOutcome.Route = Attempt.Route;
			if (OutOutcome.Last.bPlanned || Retry >= Params.MaxRetries)
			{
				return;
			}

			TArray<FNavigationPortalEdge> Edges;
			for (int32 Index = 0; Index < Attempt.Corridor.Portals.Num(); ++Index)
			{
				Edges.Add(Attempt.Mesh.MakePortalEdge(Attempt.Corridor.Portals[Index], Attempt.Corridor.Polys[Index]));
			}

			TArray<int32> RankedPortals;
			FPlanner::RankPortalsToExclude(Edges, OutOutcome.Last.Result.BlockedLocation, RankedPortals);
			// A failed search empties the attempt's corridor, so the candidates are read from it first.
			TArray<int32> CandidatePortals;
			for (int32 Rank = 0; Rank < RankedPortals.Num() && CandidatePortals.Num() < FPlanner::MaxPortalCandidatesPerRetry; ++Rank)
			{
				const int32 Portal = Attempt.Corridor.Portals[RankedPortals[Rank]];
				if (!OutOutcome.DroppedPortals.Contains(Portal))
				{
					CandidatePortals.Add(Portal);
				}
			}

			bool bFoundRoute = false;
			for (const int32 Portal : CandidatePortals)
			{
				OutOutcome.ExcludedPortals.Add(Portal);
				if (TryFindScenarioRoute(Attempt, OutOutcome.ExcludedPortals))
				{
					bFoundRoute = true;
					break;
				}

				OutOutcome.ExcludedPortals.Pop(EAllowShrinking::No);
				OutOutcome.DroppedPortals.Add(Portal);
			}

			if (!bFoundRoute)
			{
				return;
			}
		}
	}

	bool TryDrawLocationOnMesh(const FTestNavMesh& Mesh, const FTestGrid& Grid, FDeterministicRandom& InOutRandom, FVector2D& OutLocation)
	{
		for (int32 Draw = 0; Draw < PresetPairs::MaxLocationDraws; ++Draw)
		{
			const double X = InOutRandom.Next() * Grid.NumColumns * Grid.CellSize;
			const double Y = InOutRandom.Next() * Grid.NumRows * Grid.CellSize;
			InOutRandom.Next();
			OutLocation = FVector2D(X, Y);
			if (Mesh.FindPolyContaining(OutLocation, LocatePointTolerance) != INDEX_NONE)
			{
				return true;
			}
		}

		return false;
	}
}
