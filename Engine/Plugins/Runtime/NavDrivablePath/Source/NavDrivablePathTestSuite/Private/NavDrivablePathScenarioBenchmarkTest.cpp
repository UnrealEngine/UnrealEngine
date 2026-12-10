// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AITestsCommon.h"
#include "Algo/Sort.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/SortedMap.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavDrivablePathArcNavMeshPath.h"
#include "NavDrivablePathTestingActor.h"
#include "NavDrivablePathTestLoadedRecastWorld.h"
#include "NavDrivablePathTestRecastPath.h"
#include "NavDrivablePathTestSettings.h"
#include "NavDrivablePathTestsCommon.h"
#include "NavDrivablePathTypes.h"
#include "NavMesh/RecastNavMesh.h"
#include "Templates/Tuple.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/SoftObjectPath.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		constexpr int32 NumSlowestScenarioPairsLogged = 5;

		/** Holds the percentiles logged for the per-pair planner times, solve counts and path lengths. */
		constexpr double ScenarioBenchmarkMedianFraction = 0.5;
		constexpr double ScenarioBenchmarkNinetiethFraction = 0.9;
		constexpr double ScenarioBenchmarkNinetyNinthFraction = 0.99;

		/**
		 * Lists the characters that make a spreadsheet read a cell as a formula when the cell starts with one: the four formula signs, and
		 * the tab and the line breaks a spreadsheet skips in front of one.
		 */
		constexpr const TCHAR* SpreadsheetFormulaStarts = TEXT("=+-@\t\r\n");

		/** Returns the median of the values, the mean of the two middle ones for an even count, or 0 for none; sorts InOutValues in place. */
		double Median(TArray<double>& InOutValues)
		{
			if (InOutValues.IsEmpty())
			{
				return 0.;
			}

			Algo::Sort(InOutValues);
			const double MiddleRank = ScenarioBenchmarkMedianFraction * (InOutValues.Num() - 1);
			return FMath::Lerp(InOutValues[FMath::FloorToInt32(MiddleRank)], InOutValues[FMath::CeilToInt32(MiddleRank)]
				, ScenarioBenchmarkMedianFraction);
		}

		/** Holds what the benchmark keeps of one testing-actor pair over its repetitions. */
		struct FScenarioPairSample
		{
			/** Names the search-start actor, so a row of the CSV leads to an actor of the map. */
			FString StartLabel;
			ENavDrivablePathPlanStage Stage = ENavDrivablePathPlanStage::None;
			int32 NumSolves = 0;
			int32 NumRetries = 0;
			float PathLength = 0.f;
			/** Hold the median and the smallest planner time of the repetitions, from FNavDrivablePathPlanStats::PlanTimeMicroseconds. */
			double MedianPlannerMilliseconds = 0.;
			double MinPlannerMilliseconds = 0.;
		};

		/**
		 * Plans the pair Start searches NumRepetitions times through its UpdatePathfinding, without the debug geometry and the slow-plan
		 * warning whatever the actor asks for, and fills OutSample from the first plan and the planner times of all of them. False, with
		 * an error on Test, when the pair does not plan or a repetition ends at another stage or path length than the first.
		 */
		bool TryPlanPairRepeatedly(FAutomationTestBase& Test
			, ANavDrivablePathTestingActor* const Start
			, const int32 NumRepetitions
			, FScenarioPairSample& OutSample)
		{
			OutSample = FScenarioPairSample();
			OutSample.StartLabel = Start->GetActorNameOrLabel();
			// The copies that record the debug geometry count in PlanTimeMicroseconds.
			const TGuardValue<bool> PlanWithoutDebugGeometry(Start->bRecordPlanDebugGeometry, false);
			// The benchmark reports its own times, and a warning logged in a test counts against the test.
			const TGuardValue<float> PlanWithoutTimeWarning(Start->PlanParams.PlanTimeWarningSeconds, NoPlanTimeWarningSeconds);
			TArray<double> PlannerMilliseconds;
			PlannerMilliseconds.Reserve(NumRepetitions);
			for (int32 Repetition = 0; Repetition < NumRepetitions; ++Repetition)
			{
				Start->UpdatePathfinding();
				const FNavDrivablePathPlanStats& Stats = Start->PlanStats;
				// The testing actor's query allows partial paths, so a goal the search cannot reach still sets bPathExist.
				if (!Start->bPathExist || Start->bPathIsPartial)
				{
					Test.AddError(FString::Printf(TEXT("%s: the engine found no full path between the pair"), *OutSample.StartLabel));
					return false;
				}

				// A plan rejected on the navmesh after its attempt keeps the attempt's stage and has no arc path.
				if (!Start->bHasArcPath)
				{
					Test.AddError(FString::Printf(TEXT("%s: no arc path was planned; the last attempt ended at stage %s after %d solves and ")
						TEXT("%d retries")
						, *OutSample.StartLabel, *LexToString(Stats.Stage), Stats.NumPlanSolves(), Stats.NumRetries));
					return false;
				}

				if (Repetition == 0)
				{
					OutSample.Stage = Stats.Stage;
					OutSample.NumSolves = Stats.NumPlanSolves();
					OutSample.NumRetries = Stats.NumRetries;
					OutSample.PathLength = Stats.PathLength;
				}
				else if (Stats.Stage != OutSample.Stage || Stats.PathLength != OutSample.PathLength)
				{
					Test.AddError(FString::Printf(TEXT("%s: repetition %d planned at stage %s with length %.1f, the first at stage %s with ")
						TEXT("length %.1f")
						, *OutSample.StartLabel, Repetition, *LexToString(Stats.Stage), Stats.PathLength, *LexToString(OutSample.Stage)
						, OutSample.PathLength));
					return false;
				}

				PlannerMilliseconds.Add(Stats.PlanTimeMicroseconds / MicrosecondsPerMillisecond);
			}

			OutSample.MinPlannerMilliseconds = Percentile(PlannerMilliseconds, 0.);
			OutSample.MedianPlannerMilliseconds = Median(PlannerMilliseconds);
			return true;
		}

		/** Logs the stage counts, the sums and percentiles of the planner times, solve counts and path lengths, and the slowest pairs. */
		void LogScenarioSamples(FAutomationTestBase& Test, const TArray<FScenarioPairSample>& Samples, const int32 NumRepetitions)
		{
			// Sorted by stage, so the log lists the stages in the order the planner tries them.
			TSortedMap<ENavDrivablePathPlanStage, int32> NumPerStage;
			double MedianSum = 0.;
			double MinSum = 0.;
			int32 SolveSum = 0;
			TArray<double> Times;
			TArray<double> Solves;
			TArray<double> Lengths;
			for (const FScenarioPairSample& Sample : Samples)
			{
				++NumPerStage.FindOrAdd(Sample.Stage);
				MedianSum += Sample.MedianPlannerMilliseconds;
				MinSum += Sample.MinPlannerMilliseconds;
				SolveSum += Sample.NumSolves;
				Times.Add(Sample.MedianPlannerMilliseconds);
				Solves.Add(Sample.NumSolves);
				Lengths.Add(Sample.PathLength);
			}

			FString StageCounts;
			for (const TPair<ENavDrivablePathPlanStage, int32>& StageCount : NumPerStage)
			{
				StageCounts += FString::Printf(TEXT("%s%s %d"), StageCounts.IsEmpty() ? TEXT("") : TEXT(", "), *LexToString(StageCount.Key)
					, StageCount.Value);
			}

			AITEST_INFO_EX(Test, FString::Printf(TEXT("%d pairs planned, %d repetitions each; stages: %s"), Samples.Num(), NumRepetitions
				, *StageCounts));
			AITEST_INFO_EX(Test, FString::Printf(TEXT("Planner time per pair, median of its repetitions: sum %.2f ms, median %.3f, p90 %.3f, ")
				TEXT("p99 %.3f, max %.3f; sum of the smallest times %.2f ms")
				, MedianSum, Median(Times), Percentile(Times, ScenarioBenchmarkNinetiethFraction)
				, Percentile(Times, ScenarioBenchmarkNinetyNinthFraction), Percentile(Times, 1.), MinSum));
			AITEST_INFO_EX(Test, FString::Printf(TEXT("Solves per pair: sum %d, median %.0f, p90 %.0f, p99 %.0f, max %.0f; path length: ")
				TEXT("min %.0f, median %.0f, p90 %.0f, max %.0f")
				, SolveSum, Median(Solves), Percentile(Solves, ScenarioBenchmarkNinetiethFraction)
				, Percentile(Solves, ScenarioBenchmarkNinetyNinthFraction), Percentile(Solves, 1.)
				, Percentile(Lengths, 0.), Median(Lengths)
				, Percentile(Lengths, ScenarioBenchmarkNinetiethFraction), Percentile(Lengths, 1.)));

			TArray<int32> Order;
			Order.Reserve(Samples.Num());
			for (int32 Index = 0; Index < Samples.Num(); ++Index)
			{
				Order.Add(Index);
			}

			Algo::Sort(Order, [&Samples](const int32 A, const int32 B)
			{
				return Samples[A].MedianPlannerMilliseconds > Samples[B].MedianPlannerMilliseconds;
			});

			for (int32 Rank = 0; Rank < FMath::Min(NumSlowestScenarioPairsLogged, Order.Num()); ++Rank)
			{
				const FScenarioPairSample& Sample = Samples[Order[Rank]];
				AITEST_INFO_EX(Test, FString::Printf(TEXT("Slowest %d is %s: %.3f ms (smallest %.3f), %d solves, stage %s, %d retries, ")
					TEXT("path length %.0f")
					, Rank + 1, *Sample.StartLabel, Sample.MedianPlannerMilliseconds, Sample.MinPlannerMilliseconds, Sample.NumSolves
					, *LexToString(Sample.Stage), Sample.NumRetries, Sample.PathLength));
			}
		}

		FString MakeScenarioCsvRow(const FScenarioPairSample& Sample, const int32 NumRepetitions)
		{
			// An actor label can hold a comma or a quote, so it is quoted with its quotes doubled. A label that starts like a formula
			// gets an apostrophe in front, so a spreadsheet reads it as text.
			FString Label = Sample.StartLabel.Replace(TEXT("\""), TEXT("\"\""));
			if (!Label.IsEmpty() && FCString::Strchr(SpreadsheetFormulaStarts, Label[0]) != nullptr)
			{
				Label.InsertAt(0, TEXT('\''));
			}

			return FString::Printf(TEXT("\"%s\",%s,%d,%d,%.1f,%.4f,%.4f,%d\n")
				, *Label, *LexToString(Sample.Stage), Sample.NumSolves, Sample.NumRetries
				, Sample.PathLength, Sample.MedianPlannerMilliseconds, Sample.MinPlannerMilliseconds, NumRepetitions);
		}
	}

	/**
	 * Plans every testing-actor pair on a map of UNavDrivablePathTestSettings::ScenarioBenchmarkMaps several times through the actor's
	 * UpdatePathfinding and fails unless each pair plans, at whatever stage, and each search start has a label of its own. Writes each
	 * pair's planner times to Saved/Automation/NavDrivablePath/Scenarios/<Map>.csv. The test command is the map's index in the list.
	 */
	IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavDrivablePathScenarioBenchmarkTest
		, "System.AI.NavDrivablePath.Benchmark.Scenario"
		, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	void FNavDrivablePathScenarioBenchmarkTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
	{
		const TArray<FSoftObjectPath>& Maps = GetDefault<UNavDrivablePathTestSettings>()->ScenarioBenchmarkMaps;
		for (int32 Index = 0; Index < Maps.Num(); ++Index)
		{
			OutBeautifiedNames.Add(GetMapEntryName(Maps, Index));
			OutTestCommands.Add(FString::FromInt(Index));
		}
	}

	bool FNavDrivablePathScenarioBenchmarkTest::RunTest(const FString& Parameters)
	{
		const UNavDrivablePathTestSettings* const Settings = GetDefault<UNavDrivablePathTestSettings>();
		const TArray<FSoftObjectPath>& Maps = Settings->ScenarioBenchmarkMaps;
		const int32 MapIndex = FCString::Atoi(*Parameters);
		if (!Maps.IsValidIndex(MapIndex))
		{
			AddError(FString::Printf(TEXT("No scenario benchmark map at index %s"), *Parameters));
			return false;
		}

		FLoadedRecastWorld Loaded;
		if (!Loaded.Load(*this, Maps[MapIndex]))
		{
			return false;
		}

		// The config can hold any number; one plan per pair is the least that measures anything.
		const int32 NumRepetitions = FMath::Max(1, Settings->NumScenarioBenchmarkRepetitions);
		TArray<ANavDrivablePathTestingActor*> SearchStarts;
		Loaded.CollectPairedSearchStarts(*this, SearchStarts);
		TArray<FScenarioPairSample> Samples;
		Samples.Reserve(SearchStarts.Num());
		FString Csv = TEXT("StartActor,Stage,Solves,Retries,PathLength,MedianPlannerMs,MinPlannerMs,Repetitions\n");
		// A CSV row and a log line name a pair by the label of its start, so two starts with one label cannot be told apart.
		TSet<FString> StartLabels;
		for (ANavDrivablePathTestingActor* const Start : SearchStarts)
		{
			bool bIsLabelTaken = false;
			StartLabels.Add(Start->GetActorNameOrLabel(), &bIsLabelTaken);
			if (bIsLabelTaken)
			{
				AddError(FString::Printf(TEXT("%s: another search start has this label, so their rows cannot be told apart")
					, *Start->GetActorNameOrLabel()));
			}

			FScenarioPairSample Sample;
			if (!TryPlanPairRepeatedly(*this, Start, NumRepetitions, Sample))
			{
				continue;
			}

			// bHasArcPath is set from a valid FArcNavMeshPath in LastPath; the actor searches on the navmesh of its agent properties,
			// which need not be the map's default one.
			const FArcNavMeshPath* const Path = Start->LastPath.IsValid() ? Start->LastPath->CastPath<FArcNavMeshPath>() : nullptr;
			if (Path == nullptr)
			{
				AddError(FString::Printf(TEXT("%s: planned an arc path but holds none"), *Sample.StartLabel));
				continue;
			}

			AreArcPathInvariantsMet(*this, Sample.StartLabel, Cast<ARecastNavMesh>(Path->GetNavigationDataUsed()), *Path);
			Csv += MakeScenarioCsvRow(Sample, NumRepetitions);
			Samples.Add(MoveTemp(Sample));
		}

		LogScenarioSamples(*this, Samples, NumRepetitions);
		const FString CsvPath = FPaths::Combine(FPaths::AutomationDir(), TEXT("NavDrivablePath"), TEXT("Scenarios")
			, GetMapEntryName(Maps, MapIndex) + TEXT(".csv"));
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
