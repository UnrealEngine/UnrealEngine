// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformTime.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Misc/CString.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathCornerArcPlanner.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathPlanner.h"
#include "NavDrivablePathTestFragmentation.h"
#include "NavDrivablePathTestGrid.h"
#include "NavDrivablePathTestNavMesh.h"
#include "NavDrivablePathTestRouteSmoothing.h"
#include "NavDrivablePathTestScenario.h"
#include "NavDrivablePathTestsCommon.h"
#include "NavDrivablePathTypes.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/** Solve budget of the cheapest planner settings, far under the MaxSolves default. */
		constexpr int32 CheapestPlannerMaxSolves = 200;

		/** Knot strides of the two direct biarc fits, in samples. */
		constexpr int32 SmootherDenseKnotStride = 2;
		constexpr int32 SmootherSparseKnotStride = 4;

		/** Relaxation steps of the relaxed biarc variants; the long run is five times the short one. */
		constexpr int32 SmootherRelaxIterations = 40;
		constexpr int32 SmootherLongRelaxIterations = 200;

		/** Curvature step of the strong-curvature variant, ten times FBiarcChainSettings' default. */
		constexpr double SmootherStrongCurvatureStepInSpacings = 0.5;

		/** Laplacian step of the weak-Laplacian variant, a quarter of FBiarcChainSettings' default. */
		constexpr double SmootherWeakLaplacianStep = 0.05;

		/** Percentile fractions of the logged time and quality distributions. */
		constexpr double SmootherMedianFraction = 0.5;
		constexpr double SmootherNinetiethFraction = 0.9;
		constexpr double SmootherTenthFraction = 0.1;

		/** Stands for no arc in the CSV's MinArcRadius column. */
		constexpr double NoArcRadiusCsvValue = -1.;

		/** A smoothed path whose tightest arc is under this fraction of the target radius counts as a failure in the comparison. */
		constexpr double FailureRadiusFraction = 0.5;

		/** Names the map whose first pair planned by both the planner and the corner arcs is written out as geometry for a figure. */
		constexpr const TCHAR* ExampleMapName = TEXT("Town blocks");
		constexpr double ExampleChordToleranceInCells = 0.05;

		/** Holds one pair's outcome under one variant. */
		struct FVariantSample
		{
			int32 Map = 0;
			bool bOnFragments = false;
			int32 Pair = 0;
			int32 Variant = 0;
			/** Set when the variant returned a path inside the free space. */
			bool bProduced = false;
			/** Set when the variant built a path that left the free space; false when it built none or the path stayed inside. */
			bool bLeftFreeSpace = false;
			/** Holds the wall time of the variant alone. For the planner, Stats.PlanTimeMicroseconds over every attempt. */
			double VariantMilliseconds = 0.;
			/** Holds the wall time of the free-space builds the variant ran on; for the planner, all PlanWithRetries spent outside the planner. */
			double FreeSpaceMilliseconds = 0.;
			int32 NumSolves = 0;
			/** Set when the path came from the corner arcs: the planner's corner-arc attempt, or FCornerArcPlanner run on its own. */
			bool bPlannedByCornerArcs = false;
			FArcPathQuality Quality;
			/** Filled by the variants that run FCornerArcPlanner on their own. */
			FCornerArcPlanner::FStats CornerArcStats;
		};

		/** Holds one configuration the benchmark runs on every pair. */
		struct FVariant
		{
			FString Name;
			TFunction<void(const FTestScenario&, FVariantSample&)> Run;
		};

		FNavDrivablePathPlanParams MakeCheapestPlannerParams()
		{
			// One attempt on one corridor: the sparse lattice on the polygons as the only attempt, a small solve budget, no post-passes.
			FNavDrivablePathPlanParams Params = MakeCellUnitParams(Maps::TurnRadiusInCells);
			Params.MaxRetries = 0;
			Params.bBandFirstAttempt = false;
			Params.bSparseFirstAttempt = false;
			Params.PositionsPerStation = Params.SparsePositionsPerStation;
			Params.HeadingsPerStation = Params.SparseHeadingsPerStation;
			Params.StationSpacingInRadii = Params.SparseStationSpacingInRadii;
			Params.MaxSolves = CheapestPlannerMaxSolves;
			Params.NumRefineIterations = 0;
			Params.bEnableShortcutPass = false;
			return Params;
		}

		void RunPlanner(const FTestScenario& Scenario, const FNavDrivablePathPlanParams& Params, FVariantSample& InOutSample)
		{
			const double StartTime = FPlatformTime::Seconds();
			FRetryPlanOutcome Outcome;
			PlanWithRetries(Scenario, Params, Outcome);
			const double TotalMilliseconds = (FPlatformTime::Seconds() - StartTime) * MillisecondsPerSecond;
			InOutSample.bProduced = Outcome.Last.bPlanned;
			InOutSample.bPlannedByCornerArcs = Outcome.Last.bPlanned && Outcome.Last.Result.Stats.Stage == ENavDrivablePathPlanStage::CornerArcs;
			InOutSample.NumSolves = Outcome.Last.bPlanned ? Outcome.Last.Result.Stats.NumAttemptSolves() : 0;
			for (const FPlanResult& Result : Outcome.AttemptResults)
			{
				InOutSample.NumSolves += Result.Stats.NumFailedAttemptSolves;
				InOutSample.VariantMilliseconds += Result.Stats.PlanTimeMicroseconds / MicrosecondsPerMillisecond;
			}

			InOutSample.FreeSpaceMilliseconds = TotalMilliseconds - InOutSample.VariantMilliseconds;
			if (Outcome.Last.bPlanned)
			{
				InOutSample.Quality = MeasureArcPathQuality(Outcome.Last.Result.ArcPath, Outcome.Route, Params.MinTurnRadius);
			}
		}

		using FSmoother = TFunctionRef<ESmoothingResult(const FSmoothingInput&, FArcPath&, FVariantSample&)>;

		/**
		 * Builds the smoothers' free space along the route, Params.GetCornerArcFreeSpaceRange() wide as the planner builds it for its
		 * corner-arc attempt, timed apart, then times the smoother and measures its path.
		 */
		void RunSmoother(const FTestScenario& Scenario
			, const FNavDrivablePathPlanParams& Params
			, const FSmoother Smoother
			, FVariantSample& InOutSample)
		{
			const double MinTurnRadius = Params.MinTurnRadius;
			const double FreeSpaceStart = FPlatformTime::Seconds();
			FPolygonFreeSpace FreeSpace(Params);
			const bool bBuilt = MakeFreeSpaceAlongRoute(Scenario.Mesh, Scenario.Corridor.Polys, Scenario.Route, Params.GetCornerArcFreeSpaceRange()
				, FreeSpace);
			InOutSample.FreeSpaceMilliseconds = (FPlatformTime::Seconds() - FreeSpaceStart) * MillisecondsPerSecond;
			if (!bBuilt)
			{
				return;
			}

			const FSmoothingInput Input{ FreeSpace, Scenario.Route, Scenario.Start, Scenario.Goal, MinTurnRadius };
			FArcPath Path;
			const double VariantStart = FPlatformTime::Seconds();
			const ESmoothingResult Result = Smoother(Input, Path, InOutSample);
			InOutSample.VariantMilliseconds = (FPlatformTime::Seconds() - VariantStart) * MillisecondsPerSecond;
			InOutSample.bProduced = Result == ESmoothingResult::Smoothed;
			InOutSample.bLeftFreeSpace = Result == ESmoothingResult::LeftFreeSpace;
			if (Result != ESmoothingResult::NoGeometry)
			{
				InOutSample.Quality = MeasureArcPathQuality(Path, Scenario.Route, MinTurnRadius);
			}
		}

		/** Runs FCornerArcPlanner alone on Params, recording its stats, the Dubins joins as the sample's solves, and a plan as the corner arcs'. */
		void RunCornerArcs(const FTestScenario& Scenario, const FNavDrivablePathPlanParams& Params, FVariantSample& InOutSample)
		{
			RunSmoother(Scenario, Params, [&Params](const FSmoothingInput& Input, FArcPath& OutPath, FVariantSample& Sample)
			{
				FCornerArcPlanner Planner(Input.FreeSpace, Params);
				const bool bPlanned = Planner.Plan(Input.Route, Input.Start, Input.Goal, OutPath);
				Sample.bPlannedByCornerArcs = bPlanned;
				Sample.CornerArcStats = Planner.GetStats();
				Sample.NumSolves = Sample.CornerArcStats.NumSolves;
				return bPlanned ? ESmoothingResult::Smoothed : ESmoothingResult::NoGeometry;
			}, InOutSample);
		}

		FVariant MakeBiarcChainVariant(const FNavDrivablePathPlanParams& FreeSpaceParams, const FBiarcChainSettings& Settings)
		{
			FVariant Variant;
			Variant.Name = FString::Printf(TEXT("Biarc chain, %d steps, knots every %d, curvature %.2f, laplacian %.2f")
				, Settings.NumGradientIterations, Settings.KnotStride, Settings.CurvatureStepInSpacings, Settings.LaplacianStep);
			Variant.Run = [FreeSpaceParams, Settings](const FTestScenario& Scenario, FVariantSample& InOutSample)
			{
				RunSmoother(Scenario, FreeSpaceParams, [&Settings](const FSmoothingInput& Input, FArcPath& OutPath, FVariantSample&)
				{
					return SmoothWithBiarcChain(Input, Settings, OutPath);
				}, InOutSample);
			};

			return Variant;
		}

		void MakeVariants(TArray<FVariant>& OutVariants)
		{
			const FNavDrivablePathPlanParams LatticeOnly = MakeCellUnitParams(Maps::TurnRadiusInCells);
			const FNavDrivablePathPlanParams Cheapest = MakeCheapestPlannerParams();
			const FNavDrivablePathPlanParams CornerArcs = MakeCornerArcParams(Maps::TurnRadiusInCells, 1.f);
			const FNavDrivablePathPlanParams CornerArcsShrunk = MakeCornerArcParams(Maps::TurnRadiusInCells
				, FNavDrivablePathPlanParams::LowestCornerArcMinRadiusFraction);
			FNavDrivablePathPlanParams CornerArcsOnLatticeFreeSpace = CornerArcs;
			CornerArcsOnLatticeFreeSpace.CornerArcFreeSpaceRangeInRadii = CornerArcsOnLatticeFreeSpace.FreeSpaceRangeInRadii;
			OutVariants.Add({ TEXT("Planner, lattice only"), [LatticeOnly](const FTestScenario& Scenario, FVariantSample& InOutSample)
			{
				RunPlanner(Scenario, LatticeOnly, InOutSample);
			} });
			OutVariants.Add({ TEXT("Planner, cheapest"), [Cheapest](const FTestScenario& Scenario, FVariantSample& InOutSample)
			{
				RunPlanner(Scenario, Cheapest, InOutSample);
			} });
			OutVariants.Add({ TEXT("Corner arcs"), [CornerArcs](const FTestScenario& Scenario, FVariantSample& InOutSample)
			{
				RunCornerArcs(Scenario, CornerArcs, InOutSample);
			} });
			OutVariants.Add({ TEXT("Corner arcs, shrinking to a half"), [CornerArcsShrunk](const FTestScenario& Scenario, FVariantSample& InOutSample)
			{
				RunCornerArcs(Scenario, CornerArcsShrunk, InOutSample);
			} });
			// Composes the runtime sequence: the corner arcs on their own free space, then the lattice-only planner when they plan nothing.
			OutVariants.Add({ TEXT("Corner arcs, then the planner")
				, [CornerArcs, LatticeOnly](const FTestScenario& Scenario, FVariantSample& InOutSample)
			{
				RunCornerArcs(Scenario, CornerArcs, InOutSample);
				if (InOutSample.bProduced)
				{
					return;
				}

				FVariantSample Fallback;
				RunPlanner(Scenario, LatticeOnly, Fallback);
				InOutSample.bProduced = Fallback.bProduced;
				InOutSample.VariantMilliseconds += Fallback.VariantMilliseconds;
				InOutSample.FreeSpaceMilliseconds += Fallback.FreeSpaceMilliseconds;
				InOutSample.NumSolves += Fallback.NumSolves;
				InOutSample.Quality = Fallback.Quality;
			} });
			// Runs the same sequence inside the planner; PlanAlongRoute builds both free spaces before the plan, so the free-space time here
			// is the sum of both builds on every pair.
			OutVariants.Add({ TEXT("Planner, corner arcs first"), [CornerArcs](const FTestScenario& Scenario, FVariantSample& InOutSample)
			{
				RunPlanner(Scenario, CornerArcs, InOutSample);
			} });
			OutVariants.Add({ TEXT("Planner, corner arcs first on the lattice's free space")
				, [CornerArcsOnLatticeFreeSpace](const FTestScenario& Scenario, FVariantSample& InOutSample)
			{
				RunPlanner(Scenario, CornerArcsOnLatticeFreeSpace, InOutSample);
			} });
			// The direct fit at both knot strides, then the relaxation at the default steps, a stronger curvature step, a weaker Laplacian,
			// and the long run of that last setting.
			FBiarcChainSettings Direct;
			Direct.KnotStride = SmootherDenseKnotStride;
			OutVariants.Add(MakeBiarcChainVariant(CornerArcs, Direct));
			Direct.KnotStride = SmootherSparseKnotStride;
			OutVariants.Add(MakeBiarcChainVariant(CornerArcs, Direct));
			FBiarcChainSettings Relaxed = Direct;
			Relaxed.NumGradientIterations = SmootherRelaxIterations;
			OutVariants.Add(MakeBiarcChainVariant(CornerArcs, Relaxed));
			Relaxed.CurvatureStepInSpacings = SmootherStrongCurvatureStepInSpacings;
			OutVariants.Add(MakeBiarcChainVariant(CornerArcs, Relaxed));
			Relaxed.LaplacianStep = SmootherWeakLaplacianStep;
			OutVariants.Add(MakeBiarcChainVariant(CornerArcs, Relaxed));
			Relaxed.NumGradientIterations = SmootherLongRelaxIterations;
			OutVariants.Add(MakeBiarcChainVariant(CornerArcs, Relaxed));
		}

		void AppendPolyline(const TCHAR* const Kind, const TConstArrayView<FVector2D> Points, FString& InOutCsv)
		{
			for (int32 Index = 0; Index < Points.Num(); ++Index)
			{
				InOutCsv += FString::Printf(TEXT("%s,%d,%.4f,%.4f\n"), Kind, Index, Points[Index].X, Points[Index].Y);
			}
		}

		/**
		 * Writes the route, the free-space walls, the planner's path and the corner arcs path of one pair to
		 * Saved/Automation/NavDrivablePath/RouteSmoothersExample.csv; false when either method produced no path there.
		 */
		bool TryWriteExampleGeometry(const FTestScenario& Scenario)
		{
			const FNavDrivablePathPlanParams Params = MakeCornerArcParams(Maps::TurnRadiusInCells, 1.f);
			FPolygonFreeSpace FreeSpace(Params);
			if (!MakeFreeSpaceAlongRoute(Scenario.Mesh, Scenario.Corridor.Polys, Scenario.Route, Params.GetCornerArcFreeSpaceRange(), FreeSpace))
			{
				return false;
			}

			FCornerArcPlanner CornerArcPlanner(FreeSpace, Params);
			FArcPath CornerArcsPath;
			if (!CornerArcPlanner.Plan(Scenario.Route, Scenario.Start, Scenario.Goal, CornerArcsPath))
			{
				return false;
			}

			FRetryPlanOutcome Outcome;
			PlanWithRetries(Scenario, MakeCellUnitParams(Maps::TurnRadiusInCells), Outcome);
			if (!Outcome.Last.bPlanned)
			{
				return false;
			}

			FString Csv = TEXT("Kind,Index,X,Y\n");
			AppendPolyline(TEXT("route"), Scenario.Route, Csv);
			TArray<FVector2D> Points;
			TArray<int32> PrimitiveIndices;
			Outcome.Last.Result.ArcPath.Tessellate(ExampleChordToleranceInCells, Points, PrimitiveIndices);
			AppendPolyline(TEXT("planner"), Points, Csv);
			CornerArcsPath.Tessellate(ExampleChordToleranceInCells, Points, PrimitiveIndices);
			AppendPolyline(TEXT("corner_arcs"), Points, Csv);
			int32 WallIndex = 0;
			for (const FWall& Wall : FreeSpace.GetWalls())
			{
				Csv += FString::Printf(TEXT("wall,%d,%.4f,%.4f\nwall,%d,%.4f,%.4f\n"), WallIndex, Wall.Start.X, Wall.Start.Y, WallIndex, Wall.End.X
					, Wall.End.Y);
				++WallIndex;
			}

			const FString Path = FPaths::Combine(FPaths::AutomationDir(), TEXT("NavDrivablePath"), TEXT("RouteSmoothersExample.csv"));
			return FFileHelper::SaveStringToFile(Csv, *Path);
		}

		FString MakeSmootherCsvRow(const FVariantSample& Sample, const FString& VariantName)
		{
			const FArcPathQuality& Quality = Sample.Quality;
			const double MinArcRadius = Quality.MinArcRadius == TNumericLimits<double>::Max() ? NoArcRadiusCsvValue : Quality.MinArcRadius;
			// The variant names hold commas, so they are quoted.
			return FString::Printf(TEXT("%s,%s,%d,\"%s\",%d,%d,%d,%.4f,%.4f,%d,%.2f,%.3f,%.4f,%.3f,%d,%d\n")
				, Maps::NamedMaps[Sample.Map].Name, Sample.bOnFragments ? TEXT("fragments") : TEXT("rectangles"), Sample.Pair, *VariantName
				, Sample.bProduced ? 1 : 0, Sample.bLeftFreeSpace ? 1 : 0, Sample.bPlannedByCornerArcs ? 1 : 0, Sample.VariantMilliseconds
				, Sample.FreeSpaceMilliseconds, Sample.NumSolves, Quality.Length, MinArcRadius, Quality.FractionOfLengthBelowMinTurnRadius
				, Quality.MaxDistanceFromRoute, Quality.NumTurnSignChanges, Quality.NumPrimitives);
		}
	}

	/**
	 * Runs every variant of MakeVariants on the preset pairs, logs each variant's produced counts, time percentiles and quality measures,
	 * and writes every sample to Saved/Automation/NavDrivablePath/RouteSmoothers.csv. Only a missing route fails the test.
	 */
	struct FNavDrivablePathTest_BenchmarkRouteSmoothersOverThePresetMaps : FAITestBase
	{
		bool bExampleWritten = false;

		/** Appends one sample per variant for PresetPairs::PairsPerMap pairs; false when the mesh holds too few reachable pairs. */
		bool RunPairsOnMesh(const int32 MapIndex, const bool bOnFragments, const TArray<FVariant>& Variants, TArray<FVariantSample>& InOutSamples)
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
				const int32 Pair = Pairs++;

				for (int32 VariantIndex = 0; VariantIndex < Variants.Num(); ++VariantIndex)
				{
					FVariantSample& Sample = InOutSamples.AddDefaulted_GetRef();
					Sample.Map = MapIndex;
					Sample.bOnFragments = bOnFragments;
					Sample.Pair = Pair;
					Sample.Variant = VariantIndex;
					Variants[VariantIndex].Run(Scenario, Sample);
				}

				// The figure wants a route with corners, so a two-point route is passed over.
				if (!bExampleWritten && FCString::Strcmp(Maps::NamedMaps[MapIndex].Name, ExampleMapName) == 0 && !bOnFragments
					&& Scenario.Route.Num() >= 4)
				{
					bExampleWritten = TryWriteExampleGeometry(Scenario);
				}
			}

			return Pairs == PresetPairs::PairsPerMap;
		}

		void LogVariant(const int32 VariantIndex, const TArray<FVariant>& Variants, const TArray<FVariantSample>& Samples) const
		{
			int32 NumVariantPairs = 0;
			int32 NumProduced = 0;
			int32 NumByCornerArcs = 0;
			int32 NumLeftFreeSpace = 0;
			int32 NumUnderHalfRadius = 0;
			int32 NumUnderRadius = 0;
			int32 NumSignChanges = 0;
			int32 NumPrimitives = 0;
			double FractionUnderRadius = 0.;
			TArray<double> VariantTimes;
			TArray<double> TotalTimes;
			TArray<double> DistancesFromRoute;
			TArray<double> MinRadii;
			FCornerArcPlanner::FStats CornerArcs;
			for (const FVariantSample& Sample : Samples)
			{
				if (Sample.Variant != VariantIndex)
				{
					continue;
				}

				++NumVariantPairs;
				VariantTimes.Add(Sample.VariantMilliseconds);
				TotalTimes.Add(Sample.VariantMilliseconds + Sample.FreeSpaceMilliseconds);
				NumLeftFreeSpace += Sample.bLeftFreeSpace ? 1 : 0;
				CornerArcs.Add(Sample.CornerArcStats);
				if (!Sample.bProduced)
				{
					continue;
				}

				++NumProduced;
				NumByCornerArcs += Sample.bPlannedByCornerArcs ? 1 : 0;
				const FArcPathQuality& Quality = Sample.Quality;
				NumUnderHalfRadius += Quality.MinArcRadius < FailureRadiusFraction * Maps::TurnRadiusInCells ? 1 : 0;
				NumUnderRadius += Quality.FractionOfLengthBelowMinTurnRadius > 0. ? 1 : 0;
				NumSignChanges += Quality.NumTurnSignChanges;
				NumPrimitives += Quality.NumPrimitives;
				FractionUnderRadius += Quality.FractionOfLengthBelowMinTurnRadius;
				DistancesFromRoute.Add(Quality.MaxDistanceFromRoute);
				MinRadii.Add(Quality.MinArcRadius == TNumericLimits<double>::Max() ? Maps::TurnRadiusInCells : Quality.MinArcRadius);
			}

			const TCHAR* const Name = *Variants[VariantIndex].Name;
			AITEST_INFO(FString::Printf(TEXT("%s: %d of %d pairs produced a path inside the free space (%d by the corner arcs), %d left it; %d of ")
				TEXT("the paths have an arc under half the radius, %d have one under the radius")
				, Name, NumProduced, NumVariantPairs, NumByCornerArcs, NumLeftFreeSpace, NumUnderHalfRadius, NumUnderRadius));
			AITEST_INFO(FString::Printf(TEXT("%s: variant time median %.3f ms, p90 %.3f, max %.3f; with the free-space build median %.3f, p90 %.3f, ")
				TEXT("max %.3f")
				, Name, Percentile(VariantTimes, SmootherMedianFraction), Percentile(VariantTimes, SmootherNinetiethFraction)
				, Percentile(VariantTimes, 1.), Percentile(TotalTimes, SmootherMedianFraction), Percentile(TotalTimes, SmootherNinetiethFraction)
				, Percentile(TotalTimes, 1.)));
			// Divides the per-path sums; at least one so a variant that produced nothing logs zeros.
			const double ProducedDivisor = FMath::Max(1, NumProduced);
			AITEST_INFO(FString::Printf(TEXT("%s: min radius median %.2f, p10 %.2f, min %.2f (target %.0f); length under the radius %.1f%% ")
				TEXT("on average; distance from the route median %.2f, max %.2f; %.2f sign changes and %.1f primitives per path")
				, Name, Percentile(MinRadii, SmootherMedianFraction), Percentile(MinRadii, SmootherTenthFraction), Percentile(MinRadii, 0.)
				, Maps::TurnRadiusInCells, PercentPerUnit * FractionUnderRadius / ProducedDivisor
				, Percentile(DistancesFromRoute, SmootherMedianFraction), Percentile(DistancesFromRoute, 1.)
				, NumSignChanges / ProducedDivisor, NumPrimitives / ProducedDivisor));
			if (CornerArcs.NumRounds > 0)
			{
				AITEST_INFO(FString::Printf(TEXT("%s: %d corners over the pairs, %.2f repair rounds per pair; chains dropped for a pair of circles ")
					TEXT("with no join %d, a looping arc %d, leaving the free space %d; %d Dubins joins in %d searches; %d corners dropped; ")
					TEXT("%d runs ended at the radius floor")
					, Name, CornerArcs.NumCorners, static_cast<double>(CornerArcs.NumRounds) / FMath::Max(1, NumVariantPairs)
					, CornerArcs.NumJoinFailures, CornerArcs.NumLoopFailures, CornerArcs.NumContainmentFailures, CornerArcs.NumJoins
					, CornerArcs.NumSolves, CornerArcs.NumCornersDropped, CornerArcs.NumRadiusFloorFailures));
			}
		}

		virtual bool InstantTest() override
		{
			TArray<FVariant> Variants;
			MakeVariants(Variants);
			TArray<FVariantSample> Samples;
			for (int32 MapIndex = 0; MapIndex < UE_ARRAY_COUNT(Maps::NamedMaps); ++MapIndex)
			{
				AITEST_TRUE(FString::Printf(TEXT("%s has %d reachable pairs on rectangles"), Maps::NamedMaps[MapIndex].Name, PresetPairs::PairsPerMap)
					, RunPairsOnMesh(MapIndex, false, Variants, Samples));
				AITEST_TRUE(FString::Printf(TEXT("%s has %d reachable pairs on fragments"), Maps::NamedMaps[MapIndex].Name, PresetPairs::PairsPerMap)
					, RunPairsOnMesh(MapIndex, true, Variants, Samples));
			}

			for (int32 VariantIndex = 0; VariantIndex < Variants.Num(); ++VariantIndex)
			{
				LogVariant(VariantIndex, Variants, Samples);
			}

			FString Csv = TEXT("Map,Decomposition,Pair,Variant,Produced,LeftFreeSpace,ByCornerArcs,VariantMs,FreeSpaceMs,Solves,Length,MinArcRadius,")
				TEXT("FractionUnderRadius,MaxDistanceFromRoute,SignChanges,Primitives\n");
			for (const FVariantSample& Sample : Samples)
			{
				Csv += MakeSmootherCsvRow(Sample, Variants[Sample.Variant].Name);
			}

			const FString CsvPath = FPaths::Combine(FPaths::AutomationDir(), TEXT("NavDrivablePath"), TEXT("RouteSmoothers.csv"));
			if (FFileHelper::SaveStringToFile(Csv, *CsvPath))
			{
				AITEST_INFO(FString::Printf(TEXT("Samples written to %s"), *CsvPath));
			}

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_BenchmarkRouteSmoothersOverThePresetMaps
		, "System.AI.NavDrivablePath.Benchmark.RouteSmoothersOverThePresetMaps");

	struct FNavDrivablePathTest_SmoothingBiarcReachesAGoalBesideAParallelStart : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// Parallel headings across a perpendicular chord: the biarc is two half turns of radius 1, and its end faces the goal's way.
			constexpr double EndTolerance = 1e-9;
			FArcPath Path;
			Path.Start = FDirectedLocation2D(FVector2D::ZeroVector, 0.);
			const FDirectedLocation2D Goal(FVector2D(0., 4.), 0.);
			FDirectedLocation2D End;
			AITEST_TRUE("the biarc is built", TryAppendBiarc(Path, Path.Start, Goal, End));
			AITEST_EQUAL("of two arcs", Path.Primitives.Num(), 2);
			AITEST_TRUE("of radius 1", FMath::IsNearlyEqual(Path.Primitives[0].Radius, 1., EndTolerance));
			AITEST_TRUE("ending at the goal state", End.Equals(Goal, EndTolerance, EndTolerance));
			AITEST_TRUE("as the path's own end does", Path.GetEnd().Equals(Goal, EndTolerance, EndTolerance));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_SmoothingBiarcReachesAGoalBesideAParallelStart
		, "System.AI.NavDrivablePath.Smoothing.BiarcReachesAGoalBesideAParallelStart");

	struct FNavDrivablePathTest_SmoothingQualityMeasuresTheInteriorOfAStraight : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// A straight across the corner of an L has both ends on the route and its middle 5 from either leg.
			constexpr double DistanceTolerance = 0.1;
			const FVector2D Route[3] = { FVector2D::ZeroVector, FVector2D(10., 0.), FVector2D(10., 10.) };
			FArcPath Path;
			Path.Start = FDirectedLocation2D(FVector2D::ZeroVector, UE_DOUBLE_PI / 4.);
			Path.Primitives.Add(FArcPath::FPrimitive{ EArcPathPrimitive::Straight, 10. * UE_DOUBLE_SQRT_2, 0. });
			const FArcPathQuality Quality = MeasureArcPathQuality(Path, Route, 1.);
			AITEST_TRUE("the middle of the straight is measured", FMath::IsNearlyEqual(Quality.MaxDistanceFromRoute, 5., DistanceTolerance));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_SmoothingQualityMeasuresTheInteriorOfAStraight
		, "System.AI.NavDrivablePath.Smoothing.QualityMeasuresTheInteriorOfAStraight");

	struct FNavDrivablePathTest_SmoothingBiarcRefusesToTurnInPlace : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FArcPath Path;
			Path.Start = FDirectedLocation2D(FVector2D::ZeroVector, 0.);
			FDirectedLocation2D End;
			AITEST_FALSE("no biarc turns in place"
				, TryAppendBiarc(Path, Path.Start, FDirectedLocation2D(FVector2D::ZeroVector, UE_DOUBLE_HALF_PI), End));
			AITEST_TRUE("and nothing was appended", Path.Primitives.IsEmpty());
			AITEST_TRUE("the start state is reached with nothing appended"
				, TryAppendBiarc(Path, Path.Start, Path.Start, End) && Path.Primitives.IsEmpty());
			AITEST_TRUE("and is the end", End.Equals(Path.Start, 0., 0.));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_SmoothingBiarcRefusesToTurnInPlace
		, "System.AI.NavDrivablePath.Smoothing.BiarcRefusesToTurnInPlace");

	struct FNavDrivablePathTest_SmoothingBiarcRefusesAJoinOnItsTarget : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// From the origin heading east to (3, -3) heading north, the join lands on the target: the first arc ends there heading south
			// and no second arc turns it around in place.
			FArcPath Path;
			Path.Start = FDirectedLocation2D(FVector2D::ZeroVector, 0.);
			FDirectedLocation2D End;
			AITEST_FALSE("the biarc is refused", TryAppendBiarc(Path, Path.Start, FDirectedLocation2D(FVector2D(3., -3.), UE_DOUBLE_HALF_PI), End));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_SmoothingBiarcRefusesAJoinOnItsTarget
		, "System.AI.NavDrivablePath.Smoothing.BiarcRefusesAJoinOnItsTarget");

	struct FNavDrivablePathTest_SmoothingBiarcReachesTheHeadingOfANearlyParallelTarget : FAITestBase
	{
		virtual bool InstantTest() override
		{
			// Tangents 1e-5 radians apart across a chord of 10: the squared difference of the tangents is under the parallel threshold,
			// where the control distance of parallel tangents, |Chord|^2 / (2 Chord . (T0 + T1)), misses the target heading by 3e-6.
			constexpr double EndTolerance = 1e-9;
			constexpr double TargetHeading = 1e-5;
			FArcPath Path;
			Path.Start = FDirectedLocation2D(FVector2D::ZeroVector, 0.);
			const FDirectedLocation2D Target(FVector2D(0., 10.), TargetHeading);
			FDirectedLocation2D End;
			AITEST_TRUE("the biarc is built", TryAppendBiarc(Path, Path.Start, Target, End));
			AITEST_TRUE("ending at the target state", End.Equals(Target, EndTolerance, EndTolerance));
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FNavDrivablePathTest_SmoothingBiarcReachesTheHeadingOfANearlyParallelTarget
		, "System.AI.NavDrivablePath.Smoothing.BiarcReachesTheHeadingOfANearlyParallelTarget");
}
