// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathPlanner.h"
#include "NavDrivablePathTestGrid.h"
#include "NavDrivablePathTestNavMesh.h"
#include "NavDrivablePathTypes.h"
#include "Templates/Function.h"

namespace UE::NavDrivablePath::Test
{
	struct FDeterministicRandom;
	struct FFragmentParams;

	/** Holds a map after erosion with its mesh, corridor, string-pulled route and end states. */
	struct FTestScenario
	{
		FTestNavMesh Mesh;
		FTestCorridor Corridor;
		TArray<FVector2D> Route;
		FDirectedLocation2D Start;
		FDirectedLocation2D Goal;
	};

	/** Erodes the map and covers it with rectangles, or with fragments when Fragments is given; sets the map's end states. */
	void BuildScenarioMesh(const FTestMap& Map, double ErodeRadiusInCells, const FFragmentParams* Fragments, FTestScenario& OutScenario);

	/** Finds the corridor between the scenario's end states, crossing no excluded portal, and string-pulls it into the route. */
	bool TryFindScenarioRoute(FTestScenario& InOutScenario, TConstArrayView<int32> ExcludedPortals = TConstArrayView<int32>());

	/** BuildScenarioMesh then TryFindScenarioRoute. */
	bool TryBuildScenario(const FTestMap& Map, double ErodeRadiusInCells, const FFragmentParams* Fragments, FTestScenario& OutScenario);

	/** One attempt of the free-space overload: its free space along the route, then the plan. */
	struct FPlanOutcome
	{
		bool bPlanned = false;
		FPlanResult Result;
		FPlanDebugGeometry Debug;
	};

	/**
	 * Plans one attempt through the prebuilt overload, which runs the corner arcs on a built free space; PlanOnPolygonSource runs them on
	 * demand, and OnDemandFreeSpace.PlansThePresetMapsAsTheBuiltFreeSpaceDoes holds the two to the same result.
	 */
	FPlanOutcome PlanAlongRoute(const FTestScenario& Scenario, const FNavDrivablePathPlanParams& Params);

	/** One attempt of the polygon-source overload over the scenario's mesh, seeded by its corridor. */
	FPlanOutcome PlanOnPolygonSource(const FTestScenario& Scenario, const FNavDrivablePathPlanParams& Params);

	/** What PlanWithRetries went through: the last attempt's outcome plus every attempt's result. */
	struct FRetryPlanOutcome
	{
		FPlanOutcome Last;
		/** Result of every attempt, the last included. */
		TArray<FPlanResult> AttemptResults;
		TArray<int32> ExcludedPortals;
		/** Portals a retry excluded and dropped again because no corridor avoided them, oldest first; later retries skip them. */
		TArray<int32> DroppedPortals;
		/** Holds the corridor and route the last attempt planned along. */
		FTestCorridor Corridor;
		TArray<FVector2D> Route;
	};

	/**
	 * Repeats the navmesh overload's retry stage on a test mesh: a failed attempt tries the first FPlanner::MaxPortalCandidatesPerRetry
	 * portals RankPortalsToExclude ranks that no earlier retry dropped, in turn until a corridor avoids one, then string-pulls that
	 * corridor, up to Params.MaxRetries more times.
	 */
	void PlanWithRetries(const FTestScenario& Scenario, const FNavDrivablePathPlanParams& Params, FRetryPlanOutcome& OutOutcome);

	/** PlanWithRetries with PlanAttempt planning each corridor in place of PlanAlongRoute; the retries read its result's blocked location. */
	void PlanWithRetries(const FTestScenario& Scenario
		, const FNavDrivablePathPlanParams& Params
		, TFunctionRef<FPlanOutcome(const FTestScenario& Attempt)> PlanAttempt
		, FRetryPlanOutcome& OutOutcome);

	/** Draw-loop constants the two preset-map benchmarks share, so both plan the same pairs. */
	namespace PresetPairs
	{
		constexpr int32 PairsPerMap = 8;
		constexpr uint32 Seed = 2026;
		constexpr int32 MaxLocationDraws = 1000;
		constexpr int32 PairDrawsPerPair = 100;
		/** Pair draws a map gets before it gives up on the remaining pairs; a map eroded into islands ends here. */
		constexpr int32 MaxPairDrawsPerMap = PairDrawsPerPair * PairsPerMap;
		constexpr double FragmentTargetAreaInCells = 30.;
	}

	/**
	 * Draws a location on the mesh; false after PresetPairs::MaxLocationDraws misses. Each candidate draws x, y and an unused heading in
	 * separate statements, so the sequence depends on the seed alone; the benchmarks' exact counts depend on that sequence.
	 */
	bool TryDrawLocationOnMesh(const FTestNavMesh& Mesh, const FTestGrid& Grid, FDeterministicRandom& InOutRandom, FVector2D& OutLocation);
}
