// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AI/Navigation/NavigationTypes.h"
#include "AITestsCommon.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Logging/LogVerbosity.h"
#include "Math/Box2D.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavDrivablePathPlanner.h"
#include "NavDrivablePathTestGrid.h"
#include "NavDrivablePathTestNavMesh.h"
#include "NavDrivablePathTestScenario.h"
#include "NavDrivablePathTestsCommon.h"
#include "NavDrivablePathTypes.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/** Turning radius of the hand-built free-space test. */
		constexpr float PipelineSmallTurnRadius = 2.f;

		/** Turning radius of the straight-corridor test. */
		constexpr float PipelineStraightCorridorTurnRadius = 3.f;

		/** Slack of a path length compared with the straight line. */
		constexpr double PipelineLengthTolerance = 1e-6;

		/** Slack of a corridor portal's distance to a location compared with the portal ranked nearest. */
		constexpr double PipelineDistanceTolerance = 1e-9;

		/** Fraction over the straight line a path on a straight corridor may run. */
		constexpr double PipelineLengthSlackFraction = 0.05;

		/** Columns and rows of the doorway hairpin map, which is shallower than the preset maps. */
		constexpr int32 DoorwayHairpinColumns = 120;
		constexpr int32 DoorwayHairpinRows = 42;

		/** Returns true when the center of some corridor polygon lies in Box. */
		bool DoesCorridorEnter(const FTestNavMesh& Mesh, const FTestCorridor& Corridor, const FBox2D& Box)
		{
			for (const int32 PolyIndex : Corridor.Polys)
			{
				if (Box.IsInside(Mesh.Polys[PolyIndex].Center))
				{
					return true;
				}
			}

			return false;
		}

		/** Returns true when no portal of the corridor is nearer Location than the given one, within PipelineDistanceTolerance. */
		bool IsNearestCorridorPortal(const FTestNavMesh& Mesh, const FTestCorridor& Corridor, const FVector2D& Location, const int32 PortalIndex)
		{
			const FTestNavMesh::FPortal& Nearest = Mesh.Portals[PortalIndex];
			const double NearestDistance = Planar::DistancePointToSegment(Location, Nearest.EndA, Nearest.EndB);
			for (const int32 Other : Corridor.Portals)
			{
				const FTestNavMesh::FPortal& Portal = Mesh.Portals[Other];
				if (Planar::DistancePointToSegment(Location, Portal.EndA, Portal.EndB) < NearestDistance - PipelineDistanceTolerance)
				{
					return false;
				}
			}

			return true;
		}

		/**
		 * A hairpin into the only doorway of the goal. Lane A runs west from the start room into the side lane S, which drops through an
		 * opening into the tunnel T, the only entrance of the goal, running east. The polygon search takes A, S, the opening and T, a U-turn
		 * the lattice cannot drive; its blocked station lands beside the tunnel mouth, so the portal nearest it is the tunnel's, which no
		 * corridor avoids. A north hall joins the start room to the top of S, so a corridor that avoids the portal from A into S enters S
		 * heading south.
		 */
		FTestMap MakeDoorwayHairpin()
		{
			FTestGrid Grid(DoorwayHairpinColumns, DoorwayHairpinRows);
			Grid.FillAll(true);
			// Carves the start room, the north hall, lane S, lane A, the opening and tunnel T, in that order.
			Grid.FillRect(90, 3, 118, 31, false);
			Grid.FillRect(55, 3, 90, 13, false);
			Grid.FillRect(55, 12, 64, 31, false);
			Grid.FillRect(56, 26, 90, 31, false);
			Grid.FillRect(56, 31, 63, 33, false);
			Grid.FillRect(56, 33, 118, 40, false);
			return FTestMap{ Grid, FDirectedLocation2D(FVector2D(100., 28.5), -UE_DOUBLE_HALF_PI), FDirectedLocation2D(FVector2D(110., 36.5), 0.) };
		}
	}

	struct FNavDrivablePathTest_PipelineHairpinTrapIsRejectedByTheCornerCheckAndSolvedByTheRetry : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FTestScenario Scenario;
			AITEST_TRUE("a corridor exists", TryBuildScenario(Maps::MakeHairpinTrap(), Maps::AgentRadiusInCells, nullptr, Scenario));
			// Bounds the hairpin of the hairpin trap, measured before erosion.
			const FBox2D Hairpin(FVector2D(40., 25.), FVector2D(70., 37.));
			AITEST_TRUE("the polygon search picks the hairpin", DoesCorridorEnter(Scenario.Mesh, Scenario.Corridor, Hairpin));

			FNavDrivablePathPlanParams Params = MakeCellUnitParams(Maps::TurnRadiusInCells);
			Params.MaxRetries = 0;
			FRetryPlanOutcome Single;
			PlanWithRetries(Scenario, Params, Single);
			AITEST_FALSE("the hairpin admits no path at R = 6", Single.Last.bPlanned);
			AITEST_EQUAL("the corner check rejected it", Single.Last.Result.Stats.NumCornerRejections, 1);
			AITEST_EQUAL("before any solve", Single.Last.Result.Stats.NumSolves, 0);
			AITEST_TRUE("the rejected corner is named", Single.Last.Result.BlockedLocation.IsSet());

			Params.MaxRetries = 3;
			FRetryPlanOutcome Retried;
			PlanWithRetries(Scenario, Params, Retried);
			AITEST_TRUE("the retry finds the detour", Retried.Last.bPlanned);
			AITEST_TRUE("after at least one retry", Retried.AttemptResults.Num() >= 2 && Retried.ExcludedPortals.Num() >= 1);
			AITEST_TRUE("every excluded portal left a corridor", Retried.DroppedPortals.IsEmpty());
			AITEST_FALSE("the final corridor avoids the hairpin", DoesCorridorEnter(Scenario.Mesh, Retried.Corridor, Hairpin));
			AITEST_TRUE("the path runs from start to goal", IsContinuous(Retried.Last.Result.ArcPath, Scenario.Start, Scenario.Goal));
			AITEST_TRUE("the path stays on the mesh"
				, IsPathInsideMesh(Scenario.Mesh, Retried.Last.Result.ArcPath, SampleStepInCells, InsideTolerance));

			AITEST_TRUE("the excluded portal is the corridor portal nearest the rejected corner", IsNearestCorridorPortal(Scenario.Mesh
				, Scenario.Corridor, Retried.AttemptResults[0].BlockedLocation.GetValue(), Retried.ExcludedPortals[0]));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PipelineHairpinTrapIsRejectedByTheCornerCheckAndSolvedByTheRetry
		, "System.AI.NavDrivablePath.Pipeline.HairpinTrapIsRejectedByTheCornerCheckAndSolvedByTheRetry");

	struct FNavDrivablePathTest_PipelineSliverStreetUsesTheFreeSpaceBesideTheRoute : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FTestScenario Scenario;
			AITEST_TRUE("a corridor exists", TryBuildScenario(Maps::MakeSliverStreet(), Maps::AgentRadiusInCells, nullptr, Scenario));
			const FNavDrivablePathPlanParams Params = MakeCellUnitParams(Maps::TurnRadiusInCells);
			const FPlanOutcome AlongRoute = PlanAlongRoute(Scenario, Params);
			AITEST_TRUE("the plan succeeds", AlongRoute.bPlanned);
			AITEST_TRUE("the path runs from start to goal", IsContinuous(AlongRoute.Result.ArcPath, Scenario.Start, Scenario.Goal));
			AITEST_TRUE("the path stays on the mesh", IsPathInsideMesh(Scenario.Mesh, AlongRoute.Result.ArcPath, SampleStepInCells, InsideTolerance));
			AITEST_TRUE("the slivers gave many stations", AlongRoute.Result.Stats.NumStations > 5);
			AITEST_TRUE("the free space is wider than the corridor", AlongRoute.Result.Stats.NumFreeSpacePolys > Scenario.Corridor.Polys.Num());

			// Inside the corridor polygons alone a plan exists too.
			FPolygonFreeSpace CorridorOnly(Params.GetFreeSpaceBucketSize(), Params.ContainmentTolerance);
			MakeFreeSpaceFromPolys(Scenario.Mesh, Scenario.Corridor.Polys, CorridorOnly);
			FPlanResult Restricted;
			const FPlanner Planner;
			const bool bRestricted = Planner.Plan(CorridorOnly
				, Scenario.Route
				, ToDirectedLocation(Scenario.Start)
				, ToDirectedLocation(Scenario.Goal)
				, Params
				, Restricted);
			AITEST_TRUE("the corridor polygons alone plan too", bRestricted);
			// The search weights its heuristic (HeuristicScale), so it promises no shortest path and the lengths are reported, not ordered.
			AITEST_INFO(FString::Printf(TEXT("path length %.3f on the wider free space, %.3f on the corridor polygons alone")
				, AlongRoute.Result.ArcPath.GetLength(), Restricted.ArcPath.GetLength()));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PipelineSliverStreetUsesTheFreeSpaceBesideTheRoute
		, "System.AI.NavDrivablePath.Pipeline.SliverStreetUsesTheFreeSpaceBesideTheRoute");

	struct FNavDrivablePathTest_PipelineSolveBudgetEndsTheAttempt : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FTestScenario Scenario;
			AITEST_TRUE("a corridor exists", TryBuildScenario(Maps::MakeLCorridor(), Maps::AgentRadiusInCells, nullptr, Scenario));
			FNavDrivablePathPlanParams TinyBudget = MakeCellUnitParams(Maps::TurnRadiusInCells);
			TinyBudget.MaxSolves = 2;
			const FPlanOutcome Outcome = PlanAlongRoute(Scenario, TinyBudget);
			AITEST_FALSE("two solves plan nothing", Outcome.bPlanned);
			AITEST_EQUAL("no stage produced a result"
				, static_cast<int32>(Outcome.Result.Stats.Stage), static_cast<int32>(ENavDrivablePathPlanStage::None));
			AITEST_TRUE("the budget stopped the search before the next solve"
				, Outcome.Result.Stats.NumSolves >= 2 && Outcome.Result.Stats.NumSolves <= 3);
			AITEST_FALSE("a spent budget names no blocked location", Outcome.Result.BlockedLocation.IsSet());
			AITEST_TRUE("stations and junctions were counted", Outcome.Result.Stats.NumStations > 0 && Outcome.Result.Stats.NumJunctions > 2);

			const FPlanOutcome Full = PlanAlongRoute(Scenario, MakeCellUnitParams(Maps::TurnRadiusInCells));
			AITEST_TRUE("the default budget plans", Full.bPlanned);
			AITEST_TRUE("in a lattice stage", IsLatticeStage(Full.Result.Stats.Stage));
			AITEST_TRUE("the debug geometry lists the route, stations, sampled junctions and the chain"
				, Full.Debug.Route.Num() == Scenario.Route.Num() && Full.Debug.Stations.Num() == Full.Result.Stats.NumStations
					&& Full.Debug.SampledJunctions.Num() == Full.Result.Stats.NumJunctions && Full.Debug.Junctions.Num() >= 2);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PipelineSolveBudgetEndsTheAttempt
		, "System.AI.NavDrivablePath.Pipeline.SolveBudgetEndsTheAttempt");

	struct FNavDrivablePathTest_PipelineRejectsAShortRouteAndANonPositiveRadius : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FNavDrivablePathPlanParams Params = MakeCellUnitParams(PipelineSmallTurnRadius);
			FPolygonFreeSpace FreeSpace(Params.MinTurnRadius, Params.ContainmentTolerance);
			AddRectangle(FreeSpace, 0., 0., 10., 10.);
			const FDirectedLocation Start = ToDirectedLocation(FDirectedLocation2D(FVector2D(1., 5.), 0.));
			const FDirectedLocation Goal = ToDirectedLocation(FDirectedLocation2D(FVector2D(9., 5.), 0.));
			const FPlanner Planner;
			FPlanResult Result;

			const FVector2D OnePoint[1] = { FVector2D(1., 5.) };
			AITEST_FALSE("a route of one point does not plan", Planner.Plan(FreeSpace, OnePoint, Start, Goal, Params, Result));
			AITEST_EQUAL("no stage ran", static_cast<int32>(Result.Stats.Stage), static_cast<int32>(ENavDrivablePathPlanStage::None));

			const FVector2D Route[2] = { FVector2D(1., 5.), FVector2D(9., 5.) };
			GetTestRunner().AddExpectedMessage(TEXT("rejected its parameters"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			AITEST_FALSE("a non-positive radius does not plan", Planner.Plan(FreeSpace, Route, Start, Goal, MakeCellUnitParams(0.f), Result));
			AITEST_EQUAL("no stage ran either", static_cast<int32>(Result.Stats.Stage), static_cast<int32>(ENavDrivablePathPlanStage::None));

			AITEST_TRUE("the same route plans at a positive radius", Planner.Plan(FreeSpace, Route, Start, Goal, Params, Result));
			AITEST_TRUE("the path is the straight line", FMath::IsNearlyEqual(Result.ArcPath.GetLength(), 8., PipelineLengthTolerance));
			AITEST_TRUE("a free-space plan lists no navmesh corridor", Result.PathCorridor.IsEmpty());

			// Repeated route points are dropped: a route of one point written twice is still one point, and a repeated vertex hides no corner.
			const FVector2D Repeated[2] = { FVector2D(1., 5.), FVector2D(1., 5.) };
			AITEST_FALSE("a route of one point written twice does not plan"
				, Planner.Plan(FreeSpace, Repeated, Start, Goal, Params, Result));
			const FVector2D Doubled[4] = { FVector2D(1., 5.), FVector2D(5., 5.), FVector2D(5., 5.), FVector2D(9., 5.) };
			FPlanDebugGeometry Debug;
			AITEST_TRUE("a route with a repeated vertex plans"
				, Planner.Plan(FreeSpace, Doubled, Start, Goal, Params, Result, &Debug));
			AITEST_EQUAL("with the repeated point dropped from the route", Debug.Route.Num(), 3);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PipelineRejectsAShortRouteAndANonPositiveRadius
		, "System.AI.NavDrivablePath.Pipeline.RejectsAShortRouteAndANonPositiveRadius");

	struct FNavDrivablePathTest_PipelineStraightCorridorWithAlignedStatesIsNearlyStraight : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// A notch on the bottom edge splits the room into three rectangles, the halves and the column above the notch, joined by two portals.
			FTestGrid Grid(40, 12);
			Grid.FillRect(20, 0, 21, 3, true);
			FTestScenario Scenario;
			BuildRectangleNavMesh(Grid, Scenario.Mesh);
			Scenario.Start = FDirectedLocation2D(FVector2D(3., 6.), 0.);
			Scenario.Goal = FDirectedLocation2D(FVector2D(37., 6.), 0.);
			AITEST_TRUE("a corridor exists", TryFindScenarioRoute(Scenario));
			AITEST_TRUE("the corridor crosses a portal", Scenario.Corridor.Portals.Num() >= 1);
			AITEST_EQUAL("the route is the straight line", Scenario.Route.Num(), 2);

			const FPlanOutcome Outcome = PlanAlongRoute(Scenario, MakeCellUnitParams(PipelineStraightCorridorTurnRadius));
			AITEST_TRUE("the plan succeeds", Outcome.bPlanned);
			AITEST_TRUE("the path runs from start to goal", IsContinuous(Outcome.Result.ArcPath, Scenario.Start, Scenario.Goal));
			AITEST_TRUE("the path stays on the mesh", IsPathInsideMesh(Scenario.Mesh, Outcome.Result.ArcPath, SampleStepInCells, InsideTolerance));
			const double StraightLength = FVector2D::Distance(Scenario.Start.Location, Scenario.Goal.Location);
			AITEST_TRUE("the path is within the slack of the straight line"
				, Outcome.Result.ArcPath.GetLength() < StraightLength * (1. + PipelineLengthSlackFraction));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PipelineStraightCorridorWithAlignedStatesIsNearlyStraight
		, "System.AI.NavDrivablePath.Pipeline.StraightCorridorWithAlignedStatesIsNearlyStraight");

	struct FNavDrivablePathTest_PipelineRanksThePortalNearestTheBlockedLocationOrTheNarrowestFirst : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const TArray<FNavigationPortalEdge> Edges =
			{
				FNavigationPortalEdge(FVector(10., 0., 0.), FVector(10., 20., 0.), 1)
				, FNavigationPortalEdge(FVector(30., 0., 0.), FVector(30., 4., 0.), 2)
				, FNavigationPortalEdge(FVector(50., 0., 0.), FVector(50., 12., 0.), 3)
			};

			TArray<int32> Ranked;
			FPlanner::RankPortalsToExclude(Edges, TOptional<FVector2D>(), Ranked);
			AITEST_TRUE("the narrowest portal first when nothing is blocked", Ranked == TArray<int32>({ 1, 2, 0 }));
			FPlanner::RankPortalsToExclude(Edges, TOptional<FVector2D>(FVector2D(47., 30.)), Ranked);
			AITEST_TRUE("the portal nearest the blocked location first", Ranked == TArray<int32>({ 2, 1, 0 }));
			FPlanner::RankPortalsToExclude(Edges, TOptional<FVector2D>(FVector2D(20., 2.)), Ranked);
			AITEST_TRUE("the first of equally near portals first", Ranked == TArray<int32>({ 0, 1, 2 }));
			FPlanner::RankPortalsToExclude(TConstArrayView<FNavigationPortalEdge>(), TOptional<FVector2D>(), Ranked);
			AITEST_TRUE("nothing for no edges", Ranked.IsEmpty());
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PipelineRanksThePortalNearestTheBlockedLocationOrTheNarrowestFirst
		, "System.AI.NavDrivablePath.Pipeline.RanksThePortalNearestTheBlockedLocationOrTheNarrowestFirst");

	struct FNavDrivablePathTest_PipelineRetryDropsAPortalThatLeavesNoCorridorForTheNextRanked : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FTestScenario Scenario;
			AITEST_TRUE("a corridor exists", TryBuildScenario(MakeDoorwayHairpin(), Maps::AgentRadiusInCells, nullptr, Scenario));
			// Bounds lane A of the doorway hairpin, measured after erosion.
			const FBox2D LaneA(FVector2D(63., 27.), FVector2D(91., 30.));
			AITEST_TRUE("the polygon search picks lane A", DoesCorridorEnter(Scenario.Mesh, Scenario.Corridor, LaneA));

			FNavDrivablePathPlanParams Params = MakeCellUnitParams(Maps::TurnRadiusInCells);
			Params.MaxRetries = 3;
			FRetryPlanOutcome Retried;
			PlanWithRetries(Scenario, Params, Retried);
			AITEST_EQUAL("the corner check let the hairpin through", Retried.AttemptResults[0].Stats.NumCornerRejections, 0);
			AITEST_TRUE("the blocked station is named", Retried.AttemptResults[0].BlockedLocation.IsSet());
			AITEST_EQUAL("one portal left no corridor", Retried.DroppedPortals.Num(), 1);
			AITEST_EQUAL("the next ranked portal was excluded instead", Retried.ExcludedPortals.Num(), 1);
			AITEST_TRUE("the retry plans", Retried.Last.bPlanned);
			AITEST_EQUAL("on the first retry", Retried.AttemptResults.Num(), 2);
			AITEST_FALSE("the final corridor avoids lane A", DoesCorridorEnter(Scenario.Mesh, Retried.Corridor, LaneA));
			AITEST_TRUE("the path runs from start to goal", IsContinuous(Retried.Last.Result.ArcPath, Scenario.Start, Scenario.Goal));
			AITEST_TRUE("the path stays on the mesh"
				, IsPathInsideMesh(Scenario.Mesh, Retried.Last.Result.ArcPath, SampleStepInCells, InsideTolerance));

			AITEST_TRUE("the dropped portal is the corridor portal nearest the blocked station", IsNearestCorridorPortal(Scenario.Mesh
				, Scenario.Corridor, Retried.AttemptResults[0].BlockedLocation.GetValue(), Retried.DroppedPortals[0]));
			// Bounds the tunnel mouth of the doorway hairpin, measured after erosion.
			const FBox2D TunnelMouth(FVector2D(61., 33.), FVector2D(63., 40.));
			AITEST_TRUE("and leads into the tunnel", TunnelMouth.IsInside(Scenario.Mesh.Portals[Retried.DroppedPortals[0]].GetMidpoint()));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PipelineRetryDropsAPortalThatLeavesNoCorridorForTheNextRanked
		, "System.AI.NavDrivablePath.Pipeline.RetryDropsAPortalThatLeavesNoCorridorForTheNextRanked");

	struct FNavDrivablePathTest_PipelineCorridorSearchKeepsEveryEntryIntoAPolygon : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// A hall 20 long is entered from the start room through a stub at either end and left at its far right. The near stub reaches
			// the hall at cost 1.5 and the far stub at 20.0, but the midpoint route to the exit is 21.0 through the near stub and 20.7
			// through the far one. A search that keeps one entry per polygon never reconsiders the hall and picks the near stub.
			FTestNavMesh Mesh;
			const FVector2D StartRoom[4] = { FVector2D(0., -1.), FVector2D(20., -1.), FVector2D(20., 0.), FVector2D(0., 0.) };
			const FVector2D NearStub[4] = { FVector2D(0., 0.), FVector2D(1., 0.), FVector2D(1., 1.), FVector2D(0., 1.) };
			const FVector2D FarStub[4] = { FVector2D(19., 0.), FVector2D(20., 0.), FVector2D(20., 1.), FVector2D(19., 1.) };
			const FVector2D Hall[4] = { FVector2D(0., 1.), FVector2D(20., 1.), FVector2D(20., 2.), FVector2D(0., 2.) };
			const FVector2D Exit[4] = { FVector2D(20., 1.), FVector2D(21., 1.), FVector2D(21., 2.), FVector2D(20., 2.) };
			const int32 StartRoomPoly = Mesh.AddPoly(StartRoom);
			const int32 NearStubPoly = Mesh.AddPoly(NearStub);
			const int32 FarStubPoly = Mesh.AddPoly(FarStub);
			const int32 HallPoly = Mesh.AddPoly(Hall);
			const int32 ExitPoly = Mesh.AddPoly(Exit);
			Mesh.AddPortal(StartRoomPoly, NearStubPoly, FVector2D(0., 0.), FVector2D(1., 0.));
			Mesh.AddPortal(StartRoomPoly, FarStubPoly, FVector2D(19., 0.), FVector2D(20., 0.));
			Mesh.AddPortal(NearStubPoly, HallPoly, FVector2D(0., 1.), FVector2D(1., 1.));
			Mesh.AddPortal(FarStubPoly, HallPoly, FVector2D(19., 1.), FVector2D(20., 1.));
			Mesh.AddPortal(HallPoly, ExitPoly, FVector2D(20., 1.), FVector2D(20., 2.));

			FTestCorridor Corridor;
			AITEST_TRUE("a corridor exists", FindCorridor(Mesh, FVector2D(0.5, -0.5), FVector2D(20.5, 1.5), TConstArrayView<int32>(), Corridor));
			const TArray<int32> Expected = { StartRoomPoly, FarStubPoly, HallPoly, ExitPoly };
			AITEST_TRUE("the corridor enters the hall through the far stub", Corridor.Polys == Expected);
			AITEST_EQUAL("crossing three portals", Corridor.Portals.Num(), 3);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PipelineCorridorSearchKeepsEveryEntryIntoAPolygon
		, "System.AI.NavDrivablePath.Pipeline.CorridorSearchKeepsEveryEntryIntoAPolygon");

	struct FNavDrivablePathTest_PipelineSparseLatticeRunsFirstAndTheDenseOneFollows : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FTestScenario Scenario;
			AITEST_TRUE("a corridor exists", TryBuildScenario(Maps::MakeLCorridor(), Maps::AgentRadiusInCells, nullptr, Scenario));
			FNavDrivablePathPlanParams Params = MakeCellUnitParams(Maps::TurnRadiusInCells);
			Params.bBandFirstAttempt = false;
			Params.bSparseFirstAttempt = false;
			const FPlanOutcome Dense = PlanAlongRoute(Scenario, Params);
			AITEST_TRUE("the dense lattice plans the L corridor without a sparse attempt"
				, Dense.bPlanned && Dense.Result.Stats.NumSparseAttempts == 0);

			Params.bSparseFirstAttempt = true;
			const FPlanOutcome Sparse = PlanAlongRoute(Scenario, Params);
			AITEST_TRUE("the sparse lattice plans the L corridor"
				, Sparse.bPlanned && Sparse.Result.Stats.Stage == ENavDrivablePathPlanStage::SparseLatticeOnPolygons);
			AITEST_EQUAL("one sparse attempt", Sparse.Result.Stats.NumSparseAttempts, 1);
			AITEST_EQUAL("no sparse solve was lost", Sparse.Result.Stats.NumFailedAttemptSolves, 0);
			AITEST_TRUE("with fewer junctions than the dense lattice", Sparse.Result.Stats.NumJunctions < Dense.Result.Stats.NumJunctions);

			// One junction per station, at the route point facing along the route, cannot turn the zigzag's corners; the dense lattice can.
			FTestScenario Zigzag;
			AITEST_TRUE("a zigzag corridor exists", TryBuildScenario(Maps::MakeZigzag(), Maps::AgentRadiusInCells, nullptr, Zigzag));
			Params.SparsePositionsPerStation = 1;
			Params.SparseHeadingsPerStation = 1;
			const FPlanOutcome Fallback = PlanAlongRoute(Zigzag, Params);
			AITEST_TRUE("the dense lattice plans after the sparse one fails"
				, Fallback.bPlanned && Fallback.Result.Stats.Stage == ENavDrivablePathPlanStage::LatticeOnPolygons);
			AITEST_EQUAL("one sparse attempt", Fallback.Result.Stats.NumSparseAttempts, 1);
			AITEST_TRUE("the failed sparse solves are kept", Fallback.Result.Stats.NumFailedAttemptSolves >= 1);
			AITEST_TRUE("the counters describe the dense attempt", Fallback.Result.Stats.NumJunctions > Fallback.Result.Stats.NumStations + 2);

			// A sparse lattice no coarser than the dense one is skipped.
			Params = MakeCellUnitParams(Maps::TurnRadiusInCells);
			Params.bBandFirstAttempt = false;
			Params.bSparseFirstAttempt = true;
			Params.SparsePositionsPerStation = Params.PositionsPerStation;
			Params.SparseHeadingsPerStation = Params.HeadingsPerStation;
			Params.SparseStationSpacingInRadii = Params.StationSpacingInRadii;
			AITEST_FALSE("equal settings give no sparse lattice", Params.HasSparseLattice());
			AITEST_EQUAL("so no sparse attempt runs", PlanAlongRoute(Scenario, Params).Result.Stats.NumSparseAttempts, 0);

			// The corner check reads no lattice setting, so the hairpin's rejection is counted once and the dense lattice is not tried.
			FTestScenario Hairpin;
			AITEST_TRUE("a hairpin corridor exists", TryBuildScenario(Maps::MakeHairpinTrap(), Maps::AgentRadiusInCells, nullptr, Hairpin));
			Params = MakeCellUnitParams(Maps::TurnRadiusInCells);
			Params.bBandFirstAttempt = false;
			Params.bSparseFirstAttempt = true;
			Params.MaxRetries = 0;
			FRetryPlanOutcome Rejected;
			PlanWithRetries(Hairpin, Params, Rejected);
			AITEST_FALSE("the hairpin admits no path at R = 6", Rejected.Last.bPlanned);
			AITEST_EQUAL("one corner rejection", Rejected.Last.Result.Stats.NumCornerRejections, 1);
			AITEST_EQUAL("one sparse attempt", Rejected.Last.Result.Stats.NumSparseAttempts, 1);
			AITEST_EQUAL("before any solve", Rejected.Last.Result.Stats.NumSolves, 0);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PipelineSparseLatticeRunsFirstAndTheDenseOneFollows
		, "System.AI.NavDrivablePath.Pipeline.SparseLatticeRunsFirstAndTheDenseOneFollows");

	struct FNavDrivablePathTest_PipelineBandRunsFirstAndThePolygonsFollow : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FTestScenario Scenario;
			AITEST_TRUE("a corridor exists", TryBuildScenario(Maps::MakeLCorridor(), Maps::AgentRadiusInCells, nullptr, Scenario));
			FNavDrivablePathPlanParams Params = MakeCellUnitParams(Maps::TurnRadiusInCells);
			Params.bSparseFirstAttempt = false;
			const FPlanOutcome OnBand = PlanAlongRoute(Scenario, Params);
			AITEST_TRUE("the band plans the L corridor", OnBand.bPlanned && OnBand.Result.Stats.Stage == ENavDrivablePathPlanStage::LatticeOnBand);
			AITEST_TRUE("with its walls counted", OnBand.Result.Stats.NumBandWalls > 0);
			AITEST_EQUAL("and no failed attempt", OnBand.Result.Stats.NumFailedAttemptSolves, 0);

			// The band is clipped at FreeSpaceRangeInRadii while the polygons come whole, so the open room's start, which faces against the
			// route, needs a turnaround about two radii wide that a band of 1.5 radii cannot hold; the probe range stays below the band's.
			FTestScenario Room;
			AITEST_TRUE("an open room corridor exists", TryBuildScenario(Maps::MakeOpenRoom(), Maps::AgentRadiusInCells, nullptr, Room));
			Params.FreeSpaceRangeInRadii = 1.5f;
			Params.ProbeRangeInRadii = 1.f;
			const FPlanOutcome Fallback = PlanAlongRoute(Room, Params);
			AITEST_TRUE("the polygons plan after the band fails"
				, Fallback.bPlanned && Fallback.Result.Stats.Stage == ENavDrivablePathPlanStage::LatticeOnPolygons);
			AITEST_TRUE("the band's solves are kept", Fallback.Result.Stats.NumFailedAttemptSolves >= 1);
			AITEST_TRUE("the band built for the corridor is reported", Fallback.Result.Stats.NumBandWalls > 0);

			// With the sparse lattice on, both free spaces get a sparse attempt and the band's two attempts both count as failed.
			Params.bSparseFirstAttempt = true;
			const FPlanOutcome BandAndSparse = PlanAlongRoute(Room, Params);
			AITEST_TRUE("the polygons plan after the band's sparse and dense attempts"
				, BandAndSparse.bPlanned && IsLatticeStage(BandAndSparse.Result.Stats.Stage) && !IsBandStage(BandAndSparse.Result.Stats.Stage));
			AITEST_EQUAL("one sparse attempt per free space", BandAndSparse.Result.Stats.NumSparseAttempts, 2);
			AITEST_TRUE("more solves failed than the plain band attempt lost"
				, BandAndSparse.Result.Stats.NumFailedAttemptSolves > Fallback.Result.Stats.NumFailedAttemptSolves);

			Params.bSparseFirstAttempt = false;
			Params.bBandFirstAttempt = false;
			const FPlanOutcome OnPolygons = PlanAlongRoute(Room, Params);
			AITEST_TRUE("the polygons alone plan the same route"
				, OnPolygons.bPlanned && OnPolygons.Result.Stats.Stage == ENavDrivablePathPlanStage::LatticeOnPolygons);
			AITEST_EQUAL("with no band", OnPolygons.Result.Stats.NumBandWalls, 0);
			AITEST_EQUAL("and the same solves as the fallback's polygon attempt", OnPolygons.Result.Stats.NumSolves, Fallback.Result.Stats.NumSolves);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_PipelineBandRunsFirstAndThePolygonsFollow
		, "System.AI.NavDrivablePath.Pipeline.BandRunsFirstAndThePolygonsFollow");
}
