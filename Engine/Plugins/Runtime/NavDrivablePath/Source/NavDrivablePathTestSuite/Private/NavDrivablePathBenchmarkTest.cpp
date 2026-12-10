// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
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
		struct FLatticeSample
		{
			bool bPlanned = false;
			ENavDrivablePathPlanStage Stage = ENavDrivablePathPlanStage::None;
			/** Set when the last attempt spent its solve budget. */
			bool bBudgetSpent = false;
			int32 NumSolves = 0;
			int32 NumCornerRejections = 0;
			int32 NumAttempts = 0;
			double Milliseconds = 0.;
			/** Time inside FPlanner::Plan over every attempt; the rest is the test's free-space build and corridor search. */
			double PlannerMilliseconds = 0.;
		};

		/** Pairs one run plans: PresetPairs::PairsPerMap on rectangles and again on fragments, per map. */
		constexpr int32 NumPairs = 2 * UE_ARRAY_COUNT(Maps::NamedMaps) * PresetPairs::PairsPerMap;

		/** Fraction of the pairs each polygon run must plan: seven in eight. */
		constexpr int32 RequiredPlannedNumerator = 7;
		constexpr int32 RequiredPlannedDenominator = 8;

		/** Keeps the division by the total time finite when no sample took measurable time. */
		constexpr double DivisionGuardMilliseconds = 1e-9;

		/** Percentile fractions of the logged solve and time distributions. */
		constexpr double BenchmarkMedianFraction = 0.5;
		constexpr double BenchmarkNinetiethFraction = 0.9;

		/** Appends PairsPerMap samples; returns how many planned. */
		int32 RunPairsOnMesh(const FTestMap& Map
			, const FFragmentParams* const Fragments
			, const FNavDrivablePathPlanParams& Params
			, TArray<FLatticeSample>& InOutSamples)
		{
			int32 NumPlanned = 0;
			FTestScenario Scenario;
			BuildScenarioMesh(Map, Maps::AgentRadiusInCells, Fragments, Scenario);
			FDeterministicRandom Random(PresetPairs::Seed);
			int32 Pairs = 0;
			// A draw whose route fails does not count, so a map eroded into islands ends after a bounded number of draws.
			for (int32 Draw = 0; Pairs < PresetPairs::PairsPerMap && Draw < PresetPairs::MaxPairDrawsPerMap; ++Draw)
			{
				FVector2D StartLocation;
				FVector2D GoalLocation;
				const bool bDrewStart = TryDrawLocationOnMesh(Scenario.Mesh, Map.Grid, Random, StartLocation);
				if (!bDrewStart || !TryDrawLocationOnMesh(Scenario.Mesh, Map.Grid, Random, GoalLocation))
				{
					return NumPlanned;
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
				++Pairs;

				const double StartTime = FPlatformTime::Seconds();
				FRetryPlanOutcome Outcome;
				PlanWithRetries(Scenario, Params, Outcome);
				const double Milliseconds = (FPlatformTime::Seconds() - StartTime) * MillisecondsPerSecond;
				FLatticeSample& Sample = InOutSamples.AddDefaulted_GetRef();
				Sample.Milliseconds = Milliseconds;
				Sample.bPlanned = Outcome.Last.bPlanned;
				NumPlanned += Sample.bPlanned ? 1 : 0;
				Sample.bBudgetSpent = !Outcome.Last.bPlanned && Outcome.Last.Result.Stats.NumSolves >= Params.MaxSolves;
				Sample.Stage = Outcome.Last.Result.Stats.Stage;
				Sample.NumAttempts = Outcome.AttemptResults.Num();
				Sample.NumSolves = Outcome.Last.bPlanned ? Outcome.Last.Result.Stats.NumAttemptSolves() : 0;
				for (const FPlanResult& Result : Outcome.AttemptResults)
				{
					Sample.NumSolves += Result.Stats.NumFailedAttemptSolves;
					Sample.NumCornerRejections += Result.Stats.NumCornerRejections;
					Sample.PlannerMilliseconds += Result.Stats.PlanTimeMicroseconds / MicrosecondsPerMillisecond;
				}
			}

			return NumPlanned;
		}
	}

	/**
	 * Plans random pairs on every preset map, on rectangles and on fragments, dense and sparse first, on the polygons and on the band, and
	 * logs the planned counts and the solve and time percentiles. Each polygon run must plan at least RequiredPlannedNumerator of every
	 * RequiredPlannedDenominator pairs, sparse first must plan every pair the dense lattice plans, and band first every pair the polygon runs plan.
	 */
	struct FNavDrivablePathTest_BenchmarkStationLatticeOverThePresetMaps : FAITestBase
	{
		/** One run over every map; OutPlannedPerPair holds each of the NumPairs' outcome, in draw order. */
		bool RunSuite(const FNavDrivablePathPlanParams& Params, const TCHAR* const Label, TArray<bool>& OutPlannedPerPair)
		{
			FFragmentParams Fragments;
			Fragments.TargetArea = PresetPairs::FragmentTargetAreaInCells;
			TArray<FLatticeSample> Samples;
			// The median of one time of the samples appended since First, so each map and decomposition reports its own.
			const auto MedianMilliseconds = [&Samples](const int32 First, double FLatticeSample::* const Time)
			{
				TArray<double> Milliseconds;
				for (int32 Index = First; Index < Samples.Num(); ++Index)
				{
					Milliseconds.Add(Samples[Index].*Time);
				}

				return Percentile(Milliseconds, BenchmarkMedianFraction);
			};

			for (const Maps::FNamedMap& Map : Maps::NamedMaps)
			{
				const int32 FirstOnRectangles = Samples.Num();
				const int32 OnRectangles = RunPairsOnMesh(Map.Make(), nullptr, Params, Samples);
				const double RectangleMilliseconds = MedianMilliseconds(FirstOnRectangles, &FLatticeSample::Milliseconds);
				const double RectanglePlannerMilliseconds = MedianMilliseconds(FirstOnRectangles, &FLatticeSample::PlannerMilliseconds);
				const int32 FirstOnFragments = Samples.Num();
				const int32 OnFragments = RunPairsOnMesh(Map.Make(), &Fragments, Params, Samples);
				const double FragmentMilliseconds = MedianMilliseconds(FirstOnFragments, &FLatticeSample::Milliseconds);
				const double FragmentPlannerMilliseconds = MedianMilliseconds(FirstOnFragments, &FLatticeSample::PlannerMilliseconds);
				// The time outside the planner is the test's corridor search and free-space build.
				AITEST_INFO(FString::Printf(TEXT("%s, %s: %d of %d planned on rectangles, median %.2f ms (%.2f in the planner); ")
					TEXT("%d of %d on fragments, median %.2f ms (%.2f in the planner)")
					, Label, Map.Name, OnRectangles, PresetPairs::PairsPerMap, RectangleMilliseconds, RectanglePlannerMilliseconds
					, OnFragments, PresetPairs::PairsPerMap, FragmentMilliseconds, FragmentPlannerMilliseconds));
			}

			int32 NumPlanned = 0;
			int32 NumPlannedOnSparseLattice = 0;
			int32 NumPlannedOnBand = 0;
			int32 NumBudgetSpent = 0;
			int32 NumCornerRejections = 0;
			int32 NumRetried = 0;
			double TotalMilliseconds = 0.;
			double PlannerMilliseconds = 0.;
			TArray<double> Solves;
			TArray<double> Times;
			for (const FLatticeSample& Sample : Samples)
			{
				NumPlanned += Sample.bPlanned ? 1 : 0;
				NumPlannedOnSparseLattice += IsSparseLatticeStage(Sample.Stage) ? 1 : 0;
				NumPlannedOnBand += IsBandStage(Sample.Stage) ? 1 : 0;
				NumBudgetSpent += Sample.bBudgetSpent ? 1 : 0;
				NumCornerRejections += Sample.NumCornerRejections;
				NumRetried += Sample.NumAttempts > 1 ? 1 : 0;
				TotalMilliseconds += Sample.Milliseconds;
				PlannerMilliseconds += Sample.PlannerMilliseconds;
				Solves.Add(Sample.NumSolves);
				Times.Add(Sample.Milliseconds);
			}

			const int32 NumMaps = UE_ARRAY_COUNT(Maps::NamedMaps);
			AITEST_EQUAL("every pair was planned or failed", Samples.Num(), NumPairs);
			AITEST_INFO(FString::Printf(TEXT("%s: %d of %d pairs planned at R = %.0f over %d maps on rectangles and fragments of area %.0f, ")
				TEXT("%d on the sparse lattice, %d on the band")
				, Label, NumPlanned, Samples.Num(), Maps::TurnRadiusInCells, NumMaps, Fragments.TargetArea
				, NumPlannedOnSparseLattice, NumPlannedOnBand));
			AITEST_INFO(FString::Printf(TEXT("%s: solves per plan: median %.0f, p90 %.0f, max %.0f")
				, Label, Percentile(Solves, BenchmarkMedianFraction), Percentile(Solves, BenchmarkNinetiethFraction), Percentile(Solves, 1.)));
			AITEST_INFO(FString::Printf(TEXT("%s: time per plan: median %.2f ms, p90 %.2f ms, max %.2f ms; %.0f%% of it inside the planner")
				, Label, Percentile(Times, BenchmarkMedianFraction), Percentile(Times, BenchmarkNinetiethFraction), Percentile(Times, 1.)
				, PercentPerUnit * PlannerMilliseconds / FMath::Max(TotalMilliseconds, DivisionGuardMilliseconds)));
			AITEST_INFO(FString::Printf(TEXT("%s: %d pairs retried, %d corner rejections in all, %d failures ended by the solve budget")
				, Label, NumRetried, NumCornerRejections, NumBudgetSpent));
			OutPlannedPerPair.Reset(Samples.Num());
			for (const FLatticeSample& Sample : Samples)
			{
				OutPlannedPerPair.Add(Sample.bPlanned);
			}

			return true;
		}

		/** Returns true when every pair Subset planned, Superset planned too; the runs draw the same pairs in the same order. */
		static bool PlansEveryPairOf(const TArray<bool>& Superset, const TArray<bool>& Subset)
		{
			if (Superset.Num() != Subset.Num())
			{
				return false;
			}

			for (int32 Index = 0; Index < Subset.Num(); ++Index)
			{
				if (Subset[Index] && !Superset[Index])
				{
					return false;
				}
			}

			return true;
		}

		static int32 CountPlanned(const TArray<bool>& Planned)
		{
			int32 Count = 0;
			for (const bool bPlanned : Planned)
			{
				Count += bPlanned ? 1 : 0;
			}

			return Count;
		}

		virtual bool InstantTest() override
		{
			// The polygon runs turn the band off; the band runs below turn it back on.
			FNavDrivablePathPlanParams Defaults = MakeCellUnitParams(Maps::TurnRadiusInCells);
			Defaults.bBandFirstAttempt = false;
			FNavDrivablePathPlanParams Params = Defaults;
			Params.bSparseFirstAttempt = false;
			TArray<bool> PlannedOnDense;
			if (!RunSuite(Params, TEXT("dense lattice"), PlannedOnDense))
			{
				return false;
			}

			Params.bSparseFirstAttempt = true;
			TArray<bool> PlannedSparseFirst;
			if (!RunSuite(Params, TEXT("sparse first"), PlannedSparseFirst))
			{
				return false;
			}

			AITEST_TRUE("at least seven in eight pairs plan on the polygons"
				, FMath::Min(CountPlanned(PlannedOnDense), CountPlanned(PlannedSparseFirst)) * RequiredPlannedDenominator
					>= NumPairs * RequiredPlannedNumerator);
			AITEST_TRUE("sparse first plans every pair the dense lattice plans", PlansEveryPairOf(PlannedSparseFirst, PlannedOnDense));

			// The same pairs with the band first and the polygons as the fallback, dense and sparse first.
			Params = Defaults;
			Params.bBandFirstAttempt = true;
			Params.bSparseFirstAttempt = false;
			TArray<bool> PlannedOnDenseBand;
			if (!RunSuite(Params, TEXT("dense lattice, band"), PlannedOnDenseBand))
			{
				return false;
			}

			Params.bSparseFirstAttempt = true;
			TArray<bool> PlannedSparseFirstBand;
			if (!RunSuite(Params, TEXT("sparse first, band"), PlannedSparseFirstBand))
			{
				return false;
			}

			AITEST_INFO(FString::Printf(TEXT("band: %d pairs planned on the dense lattice against the polygons' %d, %d sparse first against %d")
				, CountPlanned(PlannedOnDenseBand), CountPlanned(PlannedOnDense)
				, CountPlanned(PlannedSparseFirstBand), CountPlanned(PlannedSparseFirst)));
			AITEST_TRUE("band first plans every pair the dense polygon lattice plans", PlansEveryPairOf(PlannedOnDenseBand, PlannedOnDense));
			AITEST_TRUE("band first plans every pair sparse first plans on the polygons"
				, PlansEveryPairOf(PlannedSparseFirstBand, PlannedSparseFirst));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_BenchmarkStationLatticeOverThePresetMaps
		, "System.AI.NavDrivablePath.Benchmark.StationLatticeOverThePresetMaps");
}
