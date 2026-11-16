// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AITestsCommon.h"
#include "Algo/Sort.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformTime.h"
#include "Math/Box.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/CString.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavDrivablePathArcNavMeshPath.h"
#include "NavDrivablePathTestLoadedRecastWorld.h"
#include "NavDrivablePathTestRecastPath.h"
#include "NavDrivablePathTestSettings.h"
#include "NavDrivablePathTestsCommon.h"
#include "NavDrivablePathTypes.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/RecastNavMesh.h"
#include "UObject/SoftObjectPath.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/** Candidate draws before a map is given up as too small to place pairs on. */
		constexpr int32 MaxDraws = 1000;
		constexpr int32 NumSlowestLogged = 5;
		/** A draw within this of the navmesh horizontally snaps onto it. */
		constexpr double DrawSnapDistanceUU = 50.;
		constexpr double MillisecondsInOneSecond = 1000.;
		/** Logged percentiles of the per-plan times and solve counts. */
		constexpr double MedianPercentile = 0.5;
		constexpr double NinetiethPercentile = 0.9;
		constexpr double NinetyNinthPercentile = 0.99;

		struct FStartGoalPair
		{
			FDirectedLocation Start;
			FDirectedLocation Goal;
		};

		/** One pair planned under one parameter variant. */
		struct FPairSample
		{
			int32 PairIndex = 0;
			ENavDrivablePathPlanStage Stage = ENavDrivablePathPlanStage::None;
			/** Search, shortcut and refinement solves of every attempt, failed ones included. */
			int32 NumSolves = 0;
			int32 NumRetries = 0;
			int32 NumCornerRejections = 0;
			int32 NumRejectedBandChains = 0;
			/** Wall time of PlanArcPath: the planner plus the lift of the points onto the navmesh and the tessellation. */
			double PlanMilliseconds = 0.;
			/** Stats.PlanTimeMicroseconds: the planner alone. */
			double PlannerMilliseconds = 0.;
			float PathLength = 0.f;
		};

		struct FNamedParams
		{
			const TCHAR* Name;
			FNavDrivablePathPlanParams Params;
		};

		FVector DirectionFromHeading(const double HeadingInRadians)
		{
			return FVector(FMath::Cos(HeadingInRadians), FMath::Sin(HeadingInRadians), 0.);
		}

		double HeadingInDegrees(const FVector& Direction)
		{
			return FMath::RadiansToDegrees(FMath::Atan2(Direction.Y, Direction.X));
		}

		/** A navmesh location drawn uniformly over the navmesh bounds, or false after MaxDraws. Draws x, y, then z in separate statements. */
		bool DrawLocationOnNavMesh(const ARecastNavMesh* const NavMesh, const FBox& Bounds, FDeterministicRandom& InOutRandom, FVector& OutLocation)
		{
			if (NavMesh == nullptr)
			{
				return false;
			}

			// ProjectPoint prefers the layer nearest the drawn height among those within its tolerance, so a draw over the whole height range
			// reaches every floor of a map with several.
			// The query keeps 128 candidate polygons (dtNavMeshQuery::findNearestPoly2D); more stacked over one spot than that can hide the nearest.
			const FVector Extent(DrawSnapDistanceUU, DrawSnapDistanceUU, Bounds.GetExtent().Z + DrawSnapDistanceUU);
			for (int32 Draw = 0; Draw < MaxDraws; ++Draw)
			{
				const double X = FMath::Lerp(Bounds.Min.X, Bounds.Max.X, InOutRandom.Next());
				const double Y = FMath::Lerp(Bounds.Min.Y, Bounds.Max.Y, InOutRandom.Next());
				const double Z = FMath::Lerp(Bounds.Min.Z, Bounds.Max.Z, InOutRandom.Next());
				FNavLocation OnNavMesh;
				if (NavMesh->ProjectPoint(FVector(X, Y, Z), OnNavMesh, Extent))
				{
					OutLocation = OnNavMesh.Location;
					return true;
				}
			}

			return false;
		}

		/**
		 * Draws a start and a goal on the navmesh with a complete engine path between them, headed within 30 degrees of the route's first
		 * and last legs; false after MaxDraws candidate pairs.
		 */
		bool DrawReachablePair(UNavigationSystemV1* const NavSys
			, const ARecastNavMesh* const NavMesh
			, FDeterministicRandom& InOutRandom
			, FStartGoalPair& OutPair)
		{
			if (NavSys == nullptr || NavMesh == nullptr)
			{
				return false;
			}

			const FBox Bounds = NavMesh->GetNavMeshBounds();
			for (int32 Draw = 0; Draw < MaxDraws; ++Draw)
			{
				FVector StartLocation;
				FVector GoalLocation;
				if (!DrawLocationOnNavMesh(NavMesh, Bounds, InOutRandom, StartLocation)
					|| !DrawLocationOnNavMesh(NavMesh, Bounds, InOutRandom, GoalLocation))
				{
					return false;
				}

				FPathFindingQuery Query(nullptr, *NavMesh, StartLocation, GoalLocation);
				Query.bAllowPartialPaths = false;
				// The arcs plan on a straightened path (FArcNavMeshPath asks for it), so the legs the headings follow come from one too.
				const FNavPathSharedPtr PathToFill = NavMesh->CreatePathInstance<FNavMeshPath>(Query);
				StaticCastSharedPtr<FNavMeshPath>(PathToFill)->SetWantsRaycastStraightening(true);
				Query.PathInstanceToFill = PathToFill;
				const FPathFindingResult Result = NavSys->FindPathSync(Query);
				if (!Result.IsSuccessful() || Result.Path->IsPartial() || Result.Path->GetPathPoints().Num() < 2)
				{
					continue;
				}

				// PlanArcPath plans no path over a nav link, so such a pair would only count as a failed plan.
				const TArray<FNavPathPoint>& Points = Result.Path->GetPathPoints();
				const bool bTakesALink = Result.Path->ContainsAnyCustomLink() || Points.ContainsByPredicate([](const FNavPathPoint& Point)
				{
					return FNavMeshNodeFlags(Point.Flags).IsNavLink();
				});
				if (bTakesALink)
				{
					continue;
				}

				const FVector2D FirstLeg(Points[1].Location - Points[0].Location);
				const FVector2D LastLeg(Points.Last().Location - Points[Points.Num() - 2].Location);
				OutPair.Start.Location = StartLocation;
				OutPair.Start.Direction = DirectionFromHeading(DrawHeadingAlongLeg(FirstLeg, InOutRandom));
				OutPair.Goal.Location = GoalLocation;
				OutPair.Goal.Direction = DirectionFromHeading(DrawHeadingAlongLeg(LastLeg, InOutRandom));
				return true;
			}

			return false;
		}

		void LogVariant(FAutomationTestBase& Test
			, const TCHAR* const Name
			, const TArray<FPairSample>& Samples
			, const TArray<FStartGoalPair>& Pairs)
		{
			int32 NumPlanned = 0;
			int32 NumOnBand = 0;
			int32 NumOnSparseLattice = 0;
			int32 NumRetried = 0;
			int32 NumCornerRejections = 0;
			int32 NumRejectedBandChains = 0;
			TArray<double> Times;
			TArray<double> Solves;
			for (const FPairSample& Sample : Samples)
			{
				NumPlanned += Sample.Stage != ENavDrivablePathPlanStage::None ? 1 : 0;
				NumOnBand += IsBandStage(Sample.Stage) ? 1 : 0;
				NumOnSparseLattice += IsSparseLatticeStage(Sample.Stage) ? 1 : 0;
				NumRetried += Sample.NumRetries > 0 ? 1 : 0;
				NumCornerRejections += Sample.NumCornerRejections;
				NumRejectedBandChains += Sample.NumRejectedBandChains;
				Times.Add(Sample.PlanMilliseconds);
				Solves.Add(Sample.NumSolves);
			}

			AITEST_INFO_EX(Test, FString::Printf(TEXT("%s: %d of %d pairs planned, %d on the band, %d on the sparse lattice; %d retried, ")
				TEXT("%d corner rejections, %d band chains rejected")
				, Name, NumPlanned, Samples.Num(), NumOnBand, NumOnSparseLattice, NumRetried, NumCornerRejections, NumRejectedBandChains));
			AITEST_INFO_EX(Test, FString::Printf(TEXT("%s: time per plan median %.2f ms, p90 %.2f, p99 %.2f, max %.2f; ")
				TEXT("solves median %.0f, p90 %.0f, p99 %.0f, max %.0f")
				, Name, Percentile(Times, MedianPercentile), Percentile(Times, NinetiethPercentile), Percentile(Times, NinetyNinthPercentile)
				, Percentile(Times, 1.), Percentile(Solves, MedianPercentile), Percentile(Solves, NinetiethPercentile)
				, Percentile(Solves, NinetyNinthPercentile), Percentile(Solves, 1.)));

			TArray<int32> Order;
			for (int32 Index = 0; Index < Samples.Num(); ++Index)
			{
				Order.Add(Index);
			}

			Algo::Sort(Order, [&Samples](const int32 A, const int32 B)
			{
				return Samples[A].PlanMilliseconds > Samples[B].PlanMilliseconds;
			});

			for (int32 Rank = 0; Rank < FMath::Min(NumSlowestLogged, Order.Num()); ++Rank)
			{
				const FPairSample& Sample = Samples[Order[Rank]];
				const FStartGoalPair& Pair = Pairs[Sample.PairIndex];
				AITEST_INFO_EX(Test, FString::Printf(TEXT("%s: slowest %d is pair %d: %.2f ms, %d solves, stage %s, %d retries; ")
					TEXT("start (%.0f, %.0f, %.0f) heading %.0f, goal (%.0f, %.0f, %.0f) heading %.0f")
					, Name, Rank + 1, Sample.PairIndex, Sample.PlanMilliseconds, Sample.NumSolves, *LexToString(Sample.Stage), Sample.NumRetries
					, Pair.Start.Location.X, Pair.Start.Location.Y, Pair.Start.Location.Z, HeadingInDegrees(Pair.Start.Direction)
					, Pair.Goal.Location.X, Pair.Goal.Location.Y, Pair.Goal.Location.Z, HeadingInDegrees(Pair.Goal.Direction)));
			}
		}

		FString MakeCsvRow(const TCHAR* const Variant, const FPairSample& Sample, const FStartGoalPair& Pair)
		{
			return FString::Printf(TEXT("%s,%d,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%s,%d,%d,%d,%d,%d,%d,%.4f,%.4f,%.1f\n")
				, Variant, Sample.PairIndex, Pair.Start.Location.X, Pair.Start.Location.Y, Pair.Start.Location.Z
				, HeadingInDegrees(Pair.Start.Direction), Pair.Goal.Location.X, Pair.Goal.Location.Y, Pair.Goal.Location.Z
				, HeadingInDegrees(Pair.Goal.Direction), *LexToString(Sample.Stage)
				, IsBandStage(Sample.Stage) ? 1 : 0, IsSparseLatticeStage(Sample.Stage) ? 1 : 0, Sample.NumSolves, Sample.NumRetries
				, Sample.NumCornerRejections
				, Sample.NumRejectedBandChains, Sample.PlanMilliseconds, Sample.PlannerMilliseconds, Sample.PathLength);
		}

		/** Returns GetMapEntryName for the entry at Index over the entries' maps. */
		FString GetEntryName(const TArray<FNavDrivablePathBenchmarkMap>& Maps, const int32 Index)
		{
			TArray<FSoftObjectPath> MapPaths;
			MapPaths.Reserve(Maps.Num());
			for (const FNavDrivablePathBenchmarkMap& Entry : Maps)
			{
				MapPaths.Add(Entry.Map);
			}

			return GetMapEntryName(MapPaths, Index);
		}
	}

	/**
	 * Plans seeded pairs on a map of UNavDrivablePathTestSettings::BenchmarkMaps as configured and with the band and the sparse lattice
	 * off: planned counts, time and solve percentiles and the slowest pairs are logged, and every row goes to
	 * Saved/Automation/NavDrivablePath/Maps/<Map>.csv, or <Map>_<entry index>.csv when two entries share a map short name; the folder keeps a
	 * map named like one of the smoothing benchmarks' files from overwriting it. The test fails when a
	 * map has too few reachable pairs, a drawn pair has no engine path, or a planned path breaks an invariant. The test command is the
	 * entry's index, since one map may appear in several entries.
	 */
	IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavDrivablePathMapBenchmarkTest
		, "System.AI.NavDrivablePath.Benchmark"
		, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	void FNavDrivablePathMapBenchmarkTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
	{
		const TArray<FNavDrivablePathBenchmarkMap>& Maps = GetDefault<UNavDrivablePathTestSettings>()->BenchmarkMaps;
		for (int32 Index = 0; Index < Maps.Num(); ++Index)
		{
			OutBeautifiedNames.Add(GetEntryName(Maps, Index));
			OutTestCommands.Add(FString::FromInt(Index));
		}
	}

	bool FNavDrivablePathMapBenchmarkTest::RunTest(const FString& Parameters)
	{
		const TArray<FNavDrivablePathBenchmarkMap>& Maps = GetDefault<UNavDrivablePathTestSettings>()->BenchmarkMaps;
		const int32 MapIndex = FCString::Atoi(*Parameters);
		if (!Maps.IsValidIndex(MapIndex))
		{
			AddError(FString::Printf(TEXT("No benchmark map at index %s"), *Parameters));
			return false;
		}

		const FNavDrivablePathBenchmarkMap& Entry = Maps[MapIndex];
		if (Entry.NumPairs <= 0)
		{
			AddError(FString::Printf(TEXT("Benchmark map '%s' lists no pairs"), *Entry.Map.ToString()));
			return false;
		}

		FLoadedRecastWorld Loaded;
		if (!Loaded.Load(*this, Entry.Map))
		{
			return false;
		}

		TArray<FStartGoalPair> Pairs;
		FDeterministicRandom Random(Entry.Seed);
		for (int32 PairIndex = 0; PairIndex < Entry.NumPairs; ++PairIndex)
		{
			FStartGoalPair& Pair = Pairs.AddDefaulted_GetRef();
			if (!DrawReachablePair(Loaded.NavSys, Loaded.NavMesh, Random, Pair))
			{
				AddError(FString::Printf(TEXT("Map '%s': only %d reachable pairs found before %d draws ran out"), *Entry.Map.ToString(), PairIndex
					, MaxDraws));
				return false;
			}
		}

		FNavDrivablePathPlanParams Configured = Entry.Params;
		Configured.PlanTimeWarningSeconds = NoPlanTimeWarningSeconds;
		TArray<FNamedParams> Variants;
		Variants.Add({ TEXT("as configured"), Configured });
		Variants.Add({ TEXT("band off"), Configured });
		Variants.Last().Params.bBandFirstAttempt = false;
		Variants.Add({ TEXT("sparse off"), Configured });
		Variants.Last().Params.bSparseFirstAttempt = false;
		Variants.Add({ TEXT("band and sparse off"), Configured });
		Variants.Last().Params.bBandFirstAttempt = false;
		Variants.Last().Params.bSparseFirstAttempt = false;

		FString Csv = TEXT("Variant,Pair,StartX,StartY,StartZ,StartHeadingDeg,GoalX,GoalY,GoalZ,GoalHeadingDeg,Stage,Band,Sparse,Solves,Retries,")
			TEXT("CornerRejections,")
			TEXT("RejectedBandChains,PlanMs,PlannerMs,PathLength\n");
		for (const FNamedParams& Variant : Variants)
		{
			TArray<FPairSample> Samples;
			for (int32 PairIndex = 0; PairIndex < Pairs.Num(); ++PairIndex)
			{
				const FStartGoalPair& Pair = Pairs[PairIndex];
				FPathFindingResult Result;
				const FArcNavMeshPathSharedPtr Path = FindUnplannedArcPath(Loaded.NavMesh, Pair.Start, Pair.Goal, Variant.Params, Result);
				if (!Result.IsSuccessful())
				{
					AddError(FString::Printf(TEXT("%s: pair %d, drawn reachable, has no engine path"), Variant.Name, PairIndex));
					continue;
				}

				const double StartTime = FPlatformTime::Seconds();
				const bool bPlanned = Path->PlanArcPath();
				const double PlanMilliseconds = (FPlatformTime::Seconds() - StartTime) * MillisecondsInOneSecond;
				FPairSample& Sample = Samples.AddDefaulted_GetRef();
				Sample.PlanMilliseconds = PlanMilliseconds;
				const FNavDrivablePathPlanStats& Stats = Path->GetPlanResult().Stats;
				Sample.PairIndex = PairIndex;
				// A pair whose lift onto the navmesh failed after its attempt planned is a failed pair here, as the summary's planned count and
				// the path length say; Stats.Stage keeps the attempt.
				Sample.Stage = bPlanned ? Stats.Stage : ENavDrivablePathPlanStage::None;
				// A failed attempt's solves are already inside NumFailedAttemptSolves.
				const bool bAttemptPlanned = Stats.Stage != ENavDrivablePathPlanStage::None;
				Sample.NumSolves = (bAttemptPlanned ? Stats.NumAttemptSolves() : 0) + Stats.NumFailedAttemptSolves;
				Sample.NumRetries = Stats.NumRetries;
				Sample.NumCornerRejections = Stats.NumCornerRejections;
				Sample.NumRejectedBandChains = Stats.NumRejectedBandChains;
				Sample.PlannerMilliseconds = Stats.PlanTimeMicroseconds / MicrosecondsPerMillisecond;
				Sample.PathLength = Stats.PathLength;
				if (bPlanned)
				{
					AreArcPathInvariantsMet(*this, FString::Printf(TEXT("%s, pair %d"), Variant.Name, PairIndex), Loaded.NavMesh, *Path);
				}

				Csv += MakeCsvRow(Variant.Name, Sample, Pair);
			}

			LogVariant(*this, Variant.Name, Samples, Pairs);
		}

		const FString CsvPath = FPaths::Combine(FPaths::AutomationDir(), TEXT("NavDrivablePath"), TEXT("Maps")
			, GetEntryName(Maps, MapIndex) + TEXT(".csv"));
		if (FFileHelper::SaveStringToFile(Csv, *CsvPath))
		{
			AITEST_INFO_EX(*this, FString::Printf(TEXT("Samples written to %s"), *CsvPath));
		}
		else
		{
			AddError(FString::Printf(TEXT("Could not write %s"), *CsvPath));
		}

		return !HasAnyErrors();
	}
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
