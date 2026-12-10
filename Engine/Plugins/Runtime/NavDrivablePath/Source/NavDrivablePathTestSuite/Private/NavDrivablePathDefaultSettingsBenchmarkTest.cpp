// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformTime.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathCornerArcPlanner.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathPlanner.h"
#include "NavDrivablePathTestFragmentation.h"
#include "NavDrivablePathTestGrid.h"
#include "NavDrivablePathTestNavMesh.h"
#include "NavDrivablePathTestScenario.h"
#include "NavDrivablePathTestsCommon.h"
#include "NavDrivablePathTypes.h"
#include "Templates/UnrealTemplate.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/** Plans of each pair; a pair's times are the medians over them, which damps the drift of the host. */
		constexpr int32 DefaultSettingsRepetitions = 5;

		constexpr double DefaultSettingsMedianFraction = 0.5;
		constexpr double DefaultSettingsNinetiethFraction = 0.9;
		constexpr double DefaultSettingsMaxFraction = 1.;

		/** Two plans of one corridor whose end states differ by rounding may differ in length by this much. */
		constexpr double DefaultSettingsLengthToleranceInCells = 1e-6;

		/** An arc may round below MinTurnRadius by this much. */
		constexpr double DefaultSettingsRadiusToleranceInCells = 1e-6;

		/** Pairs one run plans: PresetPairs::PairsPerMap on rectangles and again on fragments, per map. */
		constexpr int32 DefaultSettingsNumPairs = 2 * UE_ARRAY_COUNT(Maps::NamedMaps) * PresetPairs::PairsPerMap;

		/** Fraction of the pairs the run must plan: seven in eight. */
		constexpr int32 DefaultSettingsRequiredPlannedNumerator = 7;
		constexpr int32 DefaultSettingsRequiredPlannedDenominator = 8;

		/** Stages a plan can end at, ENavDrivablePathPlanStage::None included. */
		constexpr int32 NumPlanStages = static_cast<int32>(ENavDrivablePathPlanStage::LatticeOnPolygons) + 1;

		/** One plan of one pair, with its time in three parts. */
		struct FDefaultSettingsPlan
		{
			bool bPlanned = false;
			ENavDrivablePathPlanStage Stage = ENavDrivablePathPlanStage::None;
			/** Set when a corridor of the pair went past the corner arcs to the lattice. */
			bool bReachedLattice = false;
			FArcPath Path;
			/** Hold the corridor and route of the last attempt. */
			FTestCorridor Corridor;
			TArray<FVector2D> Route;
			double BuildMilliseconds = 0.;
			double PlannerMilliseconds = 0.;
			/** Holds the time of the corridor search of a retry and of the scenario copy. */
			double TestMilliseconds = 0.;
		};

		/** One pair: where it was drawn, the plan of its first repetition, and the median times of all repetitions. */
		struct FDefaultSettingsSample
		{
			int32 Map = 0;
			bool bOnFragments = false;
			int32 Pair = 0;
			FDirectedLocation2D Start;
			FDirectedLocation2D Goal;
			FDefaultSettingsPlan Plan;
			double PluginMilliseconds = 0.;
			double BuildMilliseconds = 0.;
			double PlannerMilliseconds = 0.;
			double TestMilliseconds = 0.;
		};

		double GetMillisecondsSince(const double StartSeconds)
		{
			return (FPlatformTime::Seconds() - StartSeconds) * MillisecondsPerSecond;
		}

		/**
		 * Plans one corridor in the navmesh overload's order: the corner arcs on demand (their start timed as a build), then the lattice with
		 * LatticeParams on its free space. True when it planned; OutLatticeResult holds the lattice's result, the retry's blocked location.
		 */
		bool PlanCorridor(const FTestScenario& Scenario
			, const FNavDrivablePathPlanParams& Params
			, const FNavDrivablePathPlanParams& LatticeParams
			, FDefaultSettingsPlan& InOutPlan
			, FPlanResult& OutLatticeResult)
		{
			OutLatticeResult = FPlanResult();
			if (Params.HasCornerArcFreeSpace())
			{
				// Counts the free space's release as planner time.
				const double StageStart = FPlatformTime::Seconds();
				bool bPlanned = false;
				{
					FOnDemandPolygonFreeSpace CornerArcFreeSpace(Params);
					const bool bStarted = StartFreeSpaceAlongRoute(Scenario.Mesh, Scenario.Corridor.Polys, Scenario.Route
						, Params.GetCornerArcFreeSpaceRange(), CornerArcFreeSpace);
					const double BuildMilliseconds = GetMillisecondsSince(StageStart);
					InOutPlan.BuildMilliseconds += BuildMilliseconds;
					InOutPlan.PlannerMilliseconds -= BuildMilliseconds;
					if (bStarted)
					{
						FCornerArcPlanner CornerArcPlanner(CornerArcFreeSpace, Params);
						bPlanned = CornerArcPlanner.Plan(Scenario.Route, Scenario.Start, Scenario.Goal, InOutPlan.Path);
					}
				}

				InOutPlan.PlannerMilliseconds += GetMillisecondsSince(StageStart);
				if (bPlanned)
				{
					InOutPlan.Stage = ENavDrivablePathPlanStage::CornerArcs;
					return true;
				}
			}

			InOutPlan.bReachedLattice = true;
			const double StageStart = FPlatformTime::Seconds();
			bool bPlanned = false;
			{
				FPolygonFreeSpace FreeSpace(LatticeParams);
				const bool bBuilt = MakeFreeSpaceAlongRoute(Scenario.Mesh, Scenario.Corridor.Polys, Scenario.Route, Params.GetFreeSpaceRange()
					, FreeSpace);
				const double BuildMilliseconds = GetMillisecondsSince(StageStart);
				InOutPlan.BuildMilliseconds += BuildMilliseconds;
				InOutPlan.PlannerMilliseconds -= BuildMilliseconds;
				if (bBuilt)
				{
					const FPlanner Planner;
					bPlanned = Planner.Plan(FreeSpace, Scenario.Route, ToDirectedLocation(Scenario.Start), ToDirectedLocation(Scenario.Goal)
						, LatticeParams, OutLatticeResult);
				}
			}

			InOutPlan.PlannerMilliseconds += GetMillisecondsSince(StageStart);
			if (bPlanned)
			{
				InOutPlan.Path = OutLatticeResult.ArcPath;
				InOutPlan.Stage = OutLatticeResult.Stats.Stage;
			}

			return bPlanned;
		}

		/** Plans one pair with the retries of PlanWithRetries, each corridor by PlanCorridor. */
		void PlanPair(const FTestScenario& Scenario, const FNavDrivablePathPlanParams& Params, FDefaultSettingsPlan& OutPlan)
		{
			OutPlan = FDefaultSettingsPlan();
			const double PairStart = FPlatformTime::Seconds();
			FNavDrivablePathPlanParams LatticeParams = Params;
			// The planner runs the corner arcs on the lattice's free space when they get none of their own.
			LatticeParams.bCornerArcFirstAttempt = Params.bCornerArcFirstAttempt && !Params.HasCornerArcFreeSpace();
			FRetryPlanOutcome Outcome;
			PlanWithRetries(Scenario, Params, [&Params, &LatticeParams, &OutPlan](const FTestScenario& Attempt)
			{
				FPlanOutcome AttemptOutcome;
				AttemptOutcome.bPlanned = PlanCorridor(Attempt, Params, LatticeParams, OutPlan, AttemptOutcome.Result);
				return AttemptOutcome;
			}, Outcome);
			OutPlan.bPlanned = Outcome.Last.bPlanned;
			OutPlan.Corridor = MoveTemp(Outcome.Corridor);
			OutPlan.Route = MoveTemp(Outcome.Route);
			OutPlan.TestMilliseconds = GetMillisecondsSince(PairStart) - OutPlan.BuildMilliseconds - OutPlan.PlannerMilliseconds;
		}

		/** Returns the smallest radius among the arcs of the path; TNumericLimits<double>::Max() when it has none. */
		double GetSmallestArcRadius(const FArcPath& Path)
		{
			double Smallest = TNumericLimits<double>::Max();
			for (const FArcPath::FPrimitive& Primitive : Path.Primitives)
			{
				if (Primitive.Type != EArcPathPrimitive::Straight)
				{
					Smallest = FMath::Min(Smallest, Primitive.Radius);
				}
			}

			return Smallest;
		}

		bool IsSamePlan(const FDefaultSettingsPlan& A, const FDefaultSettingsPlan& B)
		{
			return A.bPlanned == B.bPlanned && A.Stage == B.Stage && A.Path.GetLength() == B.Path.GetLength();
		}
	}

	/**
	 * Plans the preset pairs with the default settings in cell units, the corner arcs first, in the order of the navmesh overload: the
	 * free space of the corner arcs first, the lattice's only when they fail. Logs the plugin time per plan (free-space builds and planner
	 * calls), the stages, the planned count and the path lengths, and writes one row per pair to
	 * Saved/Automation/NavDrivablePath/DefaultSettings.csv. A corner-arc plan is timed at FCornerArcPlanner::Plan, so the time FPlanner
	 * takes to record the result is left out. Every path must stay on the mesh, keep the radius and join the end states.
	 */
	struct FNavDrivablePathTest_BenchmarkDefaultSettingsOverThePresetMaps : FAITestBase
	{
		/** Appends PresetPairs::PairsPerMap samples; false when the mesh holds too few reachable pairs or a repetition planned otherwise. */
		bool RunPairsOnMesh(const int32 MapIndex, const bool bOnFragments, const FNavDrivablePathPlanParams& Params
			, TArray<FDefaultSettingsSample>& InOutSamples)
		{
			const FTestMap Map = Maps::NamedMaps[MapIndex].Make();
			FFragmentParams Fragments;
			Fragments.TargetArea = PresetPairs::FragmentTargetAreaInCells;
			FTestScenario Scenario;
			BuildScenarioMesh(Map, Maps::AgentRadiusInCells, bOnFragments ? &Fragments : nullptr, Scenario);
			FDeterministicRandom Random(PresetPairs::Seed);
			int32 Pairs = 0;
			for (int32 Draw = 0; Pairs < PresetPairs::PairsPerMap && Draw < PresetPairs::MaxPairDrawsPerMap; ++Draw)
			{
				FVector2D StartLocation;
				FVector2D GoalLocation;
				const bool bDrewStart = TryDrawLocationOnMesh(Scenario.Mesh, Map.Grid, Random, StartLocation);
				if (!bDrewStart || !TryDrawLocationOnMesh(Scenario.Mesh, Map.Grid, Random, GoalLocation))
				{
					return false;
				}

				Scenario.Start = FDirectedLocation2D(StartLocation, 0.);
				Scenario.Goal = FDirectedLocation2D(GoalLocation, 0.);
				if (!TryFindScenarioRoute(Scenario) || Scenario.Route.Num() < 2)
				{
					continue;
				}

				const FVector2D FirstLeg = Scenario.Route[1] - Scenario.Route[0];
				const FVector2D LastLeg = Scenario.Route.Last() - Scenario.Route[Scenario.Route.Num() - 2];
				const double StartHeading = DrawHeadingAlongLeg(FirstLeg, Random);
				const double GoalHeading = DrawHeadingAlongLeg(LastLeg, Random);
				Scenario.Start = FDirectedLocation2D(Scenario.Start.Location, StartHeading);
				Scenario.Goal = FDirectedLocation2D(Scenario.Goal.Location, GoalHeading);

				FDefaultSettingsSample& Sample = InOutSamples.AddDefaulted_GetRef();
				Sample.Map = MapIndex;
				Sample.bOnFragments = bOnFragments;
				Sample.Pair = Pairs++;
				Sample.Start = Scenario.Start;
				Sample.Goal = Scenario.Goal;
				TArray<double> Plugin;
				TArray<double> Build;
				TArray<double> Planner;
				TArray<double> Test;
				for (int32 Repetition = 0; Repetition < DefaultSettingsRepetitions; ++Repetition)
				{
					FDefaultSettingsPlan Plan;
					PlanPair(Scenario, Params, Plan);
					Plugin.Add(Plan.BuildMilliseconds + Plan.PlannerMilliseconds);
					Build.Add(Plan.BuildMilliseconds);
					Planner.Add(Plan.PlannerMilliseconds);
					Test.Add(Plan.TestMilliseconds);
					if (Repetition == 0)
					{
						Sample.Plan = MoveTemp(Plan);
					}
					else if (!IsSamePlan(Plan, Sample.Plan))
					{
						return false;
					}
				}

				Sample.PluginMilliseconds = Percentile(Plugin, DefaultSettingsMedianFraction);
				Sample.BuildMilliseconds = Percentile(Build, DefaultSettingsMedianFraction);
				Sample.PlannerMilliseconds = Percentile(Planner, DefaultSettingsMedianFraction);
				Sample.TestMilliseconds = Percentile(Test, DefaultSettingsMedianFraction);
			}

			return Pairs == PresetPairs::PairsPerMap;
		}

		/**
		 * Checks every planned path against the mesh, the full free space of FreeSpaceRangeInRadii, the radius and the end states, and plans
		 * its corridor again on the polygon-source overload, which must agree.
		 */
		bool CheckPaths(const TArray<FDefaultSettingsSample>& Samples, const FNavDrivablePathPlanParams& Params)
		{
			FFragmentParams Fragments;
			Fragments.TargetArea = PresetPairs::FragmentTargetAreaInCells;
			int32 NumPlanned = 0;
			FTestScenario Scenario;
			// Points at the sample the scenario's mesh was last built for.
			const FDefaultSettingsSample* MeshSample = nullptr;
			for (const FDefaultSettingsSample& Sample : Samples)
			{
				if (!Sample.Plan.bPlanned)
				{
					continue;
				}

				if (MeshSample == nullptr || Sample.Map != MeshSample->Map || Sample.bOnFragments != MeshSample->bOnFragments)
				{
					MeshSample = &Sample;
					BuildScenarioMesh(Maps::NamedMaps[Sample.Map].Make(), Maps::AgentRadiusInCells, Sample.bOnFragments ? &Fragments : nullptr
						, Scenario);
				}

				++NumPlanned;
				const FArcPath& Path = Sample.Plan.Path;
				const FString Pair = FString::Printf(TEXT("%s, %s, pair %d"), Maps::NamedMaps[Sample.Map].Name
					, Sample.bOnFragments ? TEXT("fragments") : TEXT("rectangles"), Sample.Pair);
				AITEST_TRUE(FString::Printf(TEXT("%s: the path stays on the mesh"), *Pair)
					, IsPathInsideMesh(Scenario.Mesh, Path, SampleStepInCells, InsideTolerance));
				AITEST_TRUE(FString::Printf(TEXT("%s: every arc keeps the radius"), *Pair)
					, GetSmallestArcRadius(Path) >= Params.MinTurnRadius - DefaultSettingsRadiusToleranceInCells);
				AITEST_TRUE(FString::Printf(TEXT("%s: the path joins the start and goal states"), *Pair)
					, IsContinuous(Path, Sample.Start, Sample.Goal));
				FPolygonFreeSpace FullFreeSpace(Params);
				const bool bFullBuilt = MakeFreeSpaceAlongRoute(Scenario.Mesh, Sample.Plan.Corridor.Polys, Sample.Plan.Route
					, Params.GetFreeSpaceRange(), FullFreeSpace);
				const bool bInsideFull = bFullBuilt && FullFreeSpace.IsArcPathInside(Path);
				AITEST_TRUE(FString::Printf(TEXT("%s: the path lies inside the free space of FreeSpaceRangeInRadii"), *Pair), bInsideFull);

				// The polygon-source overload runs the same stages on the corridor that planned; the end states pass through
				// FDirectedLocation, which rounds the heading.
				Scenario.Corridor = Sample.Plan.Corridor;
				Scenario.Route = Sample.Plan.Route;
				Scenario.Start = Sample.Start;
				Scenario.Goal = Sample.Goal;
				const FPlanOutcome OnSource = PlanOnPolygonSource(Scenario, Params);
				const bool bSameStage = OnSource.bPlanned && OnSource.Result.Stats.Stage == Sample.Plan.Stage;
				const bool bSameLength = FMath::IsNearlyEqual(OnSource.Result.ArcPath.GetLength(), Path.GetLength()
					, DefaultSettingsLengthToleranceInCells);
				AITEST_TRUE(FString::Printf(TEXT("%s: the polygon-source overload plans it at the same stage and length"), *Pair)
					, bSameStage && bSameLength);
			}

			AITEST_INFO(FString::Printf(TEXT("Default settings: all %d planned paths stay on the mesh, inside the free space of ")
				TEXT("FreeSpaceRangeInRadii"), NumPlanned));
			return true;
		}

		virtual bool InstantTest() override
		{
			FNavDrivablePathPlanParams Params = MakeCellUnitParams(Maps::TurnRadiusInCells);
			Params.bCornerArcFirstAttempt = true;
			TArray<FDefaultSettingsSample> Samples;
			for (int32 MapIndex = 0; MapIndex < UE_ARRAY_COUNT(Maps::NamedMaps); ++MapIndex)
			{
				for (const bool bOnFragments : { false, true })
				{
					AITEST_TRUE(FString::Printf(TEXT("%s on %s: %d reachable pairs, each planned alike every time"), Maps::NamedMaps[MapIndex].Name
						, bOnFragments ? TEXT("fragments") : TEXT("rectangles"), PresetPairs::PairsPerMap)
						, RunPairsOnMesh(MapIndex, bOnFragments, Params, Samples));
				}
			}

			AITEST_EQUAL("every pair was planned or failed", Samples.Num(), DefaultSettingsNumPairs);
			if (!CheckPaths(Samples, Params))
			{
				return false;
			}

			int32 NumPlanned = 0;
			int32 NumPerStage[NumPlanStages] = {};
			double LengthSum = 0.;
			double SmallestRadius = TNumericLimits<double>::Max();
			TArray<double> Plugin;
			TArray<double> Build;
			TArray<double> Planner;
			TArray<double> Test;
			TArray<double> LatticePlugin;
			FString Csv = TEXT("Map,Decomposition,Pair,Planned,Stage,Length,ReachedLattice,PluginMs,BuildMs,PlannerMs,TestMs\n");
			for (const FDefaultSettingsSample& Sample : Samples)
			{
				const FDefaultSettingsPlan& Plan = Sample.Plan;
				const double Length = Plan.bPlanned ? Plan.Path.GetLength() : 0.;
				NumPlanned += Plan.bPlanned ? 1 : 0;
				++NumPerStage[static_cast<int32>(Plan.Stage)];
				LengthSum += Length;
				SmallestRadius = Plan.bPlanned ? FMath::Min(SmallestRadius, GetSmallestArcRadius(Plan.Path)) : SmallestRadius;
				Plugin.Add(Sample.PluginMilliseconds);
				Build.Add(Sample.BuildMilliseconds);
				Planner.Add(Sample.PlannerMilliseconds);
				Test.Add(Sample.TestMilliseconds);
				if (Plan.bReachedLattice)
				{
					LatticePlugin.Add(Sample.PluginMilliseconds);
				}

				Csv += FString::Printf(TEXT("%s,%s,%d,%d,%s,%.6f,%d,%.4f,%.4f,%.4f,%.4f\n"), Maps::NamedMaps[Sample.Map].Name
					, Sample.bOnFragments ? TEXT("fragments") : TEXT("rectangles"), Sample.Pair, Plan.bPlanned ? 1 : 0, *LexToString(Plan.Stage)
					, Length, Plan.bReachedLattice ? 1 : 0, Sample.PluginMilliseconds, Sample.BuildMilliseconds, Sample.PlannerMilliseconds
					, Sample.TestMilliseconds);
			}

			AITEST_INFO(FString::Printf(TEXT("Default settings: %d of %d pairs planned; corner arcs %d, sparse lattice on the band %d, lattice on ")
				TEXT("the band %d, sparse lattice on the polygons %d, lattice on the polygons %d; path length sum %.3f; smallest arc radius %.6f")
				, NumPlanned, Samples.Num(), NumPerStage[static_cast<int32>(ENavDrivablePathPlanStage::CornerArcs)]
				, NumPerStage[static_cast<int32>(ENavDrivablePathPlanStage::SparseLatticeOnBand)]
				, NumPerStage[static_cast<int32>(ENavDrivablePathPlanStage::LatticeOnBand)]
				, NumPerStage[static_cast<int32>(ENavDrivablePathPlanStage::SparseLatticeOnPolygons)]
				, NumPerStage[static_cast<int32>(ENavDrivablePathPlanStage::LatticeOnPolygons)], LengthSum, SmallestRadius));
			AITEST_INFO(FString::Printf(TEXT("Default settings: plugin time per plan median %.4f ms, p90 %.4f, max %.4f; free-space builds median ")
				TEXT("%.4f, planner calls median %.4f, test work median %.4f")
				, Percentile(Plugin, DefaultSettingsMedianFraction), Percentile(Plugin, DefaultSettingsNinetiethFraction)
				, Percentile(Plugin, DefaultSettingsMaxFraction)
				, Percentile(Build, DefaultSettingsMedianFraction), Percentile(Planner, DefaultSettingsMedianFraction)
				, Percentile(Test, DefaultSettingsMedianFraction)));
			AITEST_INFO(FString::Printf(TEXT("Default settings: %d pairs reached the lattice; their plugin time median %.4f ms, p90 %.4f")
				, LatticePlugin.Num(), Percentile(LatticePlugin, DefaultSettingsMedianFraction)
				, Percentile(LatticePlugin, DefaultSettingsNinetiethFraction)));
			const FString CsvPath = FPaths::Combine(FPaths::AutomationDir(), TEXT("NavDrivablePath"), TEXT("DefaultSettings.csv"));
			AITEST_TRUE(FString::Printf(TEXT("the samples are written to %s"), *CsvPath), FFileHelper::SaveStringToFile(Csv, *CsvPath));
			AITEST_TRUE("at least seven in eight pairs plan"
				, NumPlanned * DefaultSettingsRequiredPlannedDenominator >= Samples.Num() * DefaultSettingsRequiredPlannedNumerator);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_BenchmarkDefaultSettingsOverThePresetMaps
		, "System.AI.NavDrivablePath.Benchmark.DefaultSettingsOverThePresetMaps");
}
