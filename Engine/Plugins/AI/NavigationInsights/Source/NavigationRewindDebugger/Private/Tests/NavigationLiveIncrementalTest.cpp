// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingViewModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationTypes.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "NavigationEventReadModel.h"
#include "NavigationPathfindingTrace.h"
#include "NavigationTilesTrace.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationLiveIncrementalTest,
	"System.Navigation.Insights.Pathfinding.LiveIncremental",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

namespace UE::Navigation::Rewind::LiveIncrementalTest
{
	/** One pathfind to append, so the same history can reach a model in one batch or in several. */
	struct FSpec
	{
		uint64 Id = 0;
		uint64 OwnerId = 0;
		double Time = 0.;
		uint8 Kind = 0;
		int32 EndpointCell = 0;
	};

	/**
	 * Deterministic history with clusters of repeated failures, allowed partial results and successes, so every issue
	 * rule path runs. Times rise by a fixed step; a few owners and endpoint cells keep the clusters dense.
	 */
	static TArray<FSpec> MakeSpecs(int32 FirstId, double FirstTime, int32 Count, int32 Seed)
	{
		FRandomStream Random(Seed);
		TArray<FSpec> Specs;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FSpec& Spec = Specs.AddDefaulted_GetRef();
			Spec.Id = FirstId + Index;
			Spec.OwnerId = 7 + Random.RandRange(0, 2);
			Spec.Time = FirstTime + Index * 0.05;
			Spec.Kind = static_cast<uint8>(Random.RandRange(0, 2));
			Spec.EndpointCell = Random.RandRange(0, 1);
		}

		return Specs;
	}

	static void Append(FNavigationEventReadModel& Model, const FSpec& Spec)
	{
		FPathfindingRecord Query;
		Query.Id = Spec.Id;
		Query.OwnerId = Spec.OwnerId;
		Query.WorldId = 10;
		Query.NavDataId = 8;
		Query.RecordingTime = Spec.Time;
		Query.Start = FVector(Spec.EndpointCell * 10., 0., 0.);
		Query.End = FVector(100., Spec.EndpointCell * 10., 0.);
		Query.bPartial = Spec.Kind == 1;
		Query.bAllowPartial = Spec.Kind == 1;
		Query.Result = static_cast<uint8>(Spec.Kind == 0 ? ENavigationQueryResult::Fail : ENavigationQueryResult::Success);
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Spec.Time;
		Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
		Model.AppendNavigationEvent(Event);
	}

	static void Append(FNavigationEventReadModel& Model, const TArray<FSpec>& Specs)
	{
		for (const FSpec& Spec : Specs)
		{
			Append(Model, Spec);
		}
	}

	static bool AreEqual(const FNavigationPathfindingIssue& Left, const FNavigationPathfindingIssue& Right)
	{
		return Left.Rule == Right.Rule && Left.Severity == Right.Severity && Left.OwnerId == Right.OwnerId
			&& Left.QueryIds == Right.QueryIds && Left.Reason == Right.Reason && Left.Advice == Right.Advice
			&& Left.DetectionTime == Right.DetectionTime
			&& Left.bStartEndpoint == Right.bStartEndpoint && Left.bEndEndpoint == Right.bEndEndpoint;
	}

	static bool AreEqual(const TArray<FNavigationPathfindingIssue>& Left, const TArray<FNavigationPathfindingIssue>& Right)
	{
		if (Left.Num() != Right.Num())
		{
			return false;
		}

		for (int32 Index = 0; Index < Left.Num(); ++Index)
		{
			if (!AreEqual(Left[Index], Right[Index]))
			{
				return false;
			}
		}

		return true;
	}

	static TArray<uint64> GetIds(const TArray<FNavigationPathfindingViewModel::FQueryPtr>& Queries)
	{
		TArray<uint64> Ids;
		for (const FNavigationPathfindingViewModel::FQueryPtr& Query : Queries)
		{
			Ids.Add(Query->Id);
		}

		return Ids;
	}
}

void FNavigationLiveIncrementalTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	for (const TCHAR* Case : {TEXT("AnalysisAppendOnly"), TEXT("AnalysisLateInsert"), TEXT("AnalysisReplacedRecord"),
		TEXT("AnalysisReset"),
		TEXT("ViewModelAppendOnly"), TEXT("ViewModelLateInsert")})
	{
		OutNames.Add(Case);
		OutCommands.Add(Case);
	}
}

bool FNavigationLiveIncrementalTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind::LiveIncrementalTest;
	const TArray<FSpec> First = MakeSpecs(1, 1., 120, 11);
	const TArray<FSpec> Second = MakeSpecs(1001, 8., 80, 12);
	const TArray<FSpec> Third = MakeSpecs(2001, 13., 80, 13);
	if (Parameters == TEXT("AnalysisAppendOnly"))
	{
		FNavigationEventReadModel Model;
		FNavigationEventReadModel Expected;
		FNavigationPathfindingIssueAnalysis Analysis;
		Append(Model, First);
		Model.UpdatePathfindingIssues(Analysis, 10);
		TestEqual(TEXT("The first update analyzes everything"), Analysis.GetFullUpdates(), uint64(1));
		TestEqual(TEXT("The first update analyzes every pathfind"), Analysis.GetAnalyzedQueryCount(), First.Num());
		Model.UpdatePathfindingIssues(Analysis, 10);
		TestEqual(TEXT("Nothing new is neither a full nor an append update"), Analysis.GetFullUpdates() + Analysis.GetAppendUpdates(), uint64(1));

		Append(Model, Second);
		Model.UpdatePathfindingIssues(Analysis, 10);
		TestEqual(TEXT("Appended pathfinds never start over"), Analysis.GetFullUpdates(), uint64(1));
		TestEqual(TEXT("Appended pathfinds are one append update"), Analysis.GetAppendUpdates(), uint64(1));
		TestEqual(TEXT("Only the appended pathfinds were analyzed"), Analysis.GetAnalyzedQueryCount(), First.Num() + Second.Num());
		Append(Model, Third);
		Model.UpdatePathfindingIssues(Analysis, 10);
		TestEqual(TEXT("Appended pathfinds stay incremental"), Analysis.GetFullUpdates(), uint64(1));
		TestEqual(TEXT("Every pathfind was analyzed once"), Analysis.GetAnalyzedQueryCount(), First.Num() + Second.Num() + Third.Num());

		Append(Expected, First);
		Append(Expected, Second);
		Append(Expected, Third);
		TArray<FNavigationPathfindingIssue> ExpectedIssues;
		Expected.GetPathfindingIssues(ExpectedIssues, DBL_MAX, 10);
		TestTrue(TEXT("Incremental issues equal a full analysis"), AreEqual(Analysis.GetIssues(), ExpectedIssues));
		TestTrue(TEXT("The history produces issues to compare"), !ExpectedIssues.IsEmpty());
	}
	else if (Parameters == TEXT("AnalysisLateInsert"))
	{
		FNavigationEventReadModel Model;
		FNavigationEventReadModel Expected;
		FNavigationPathfindingIssueAnalysis Analysis;
		Append(Model, First);
		Model.UpdatePathfindingIssues(Analysis, 10);
		FSpec Late = Second[0];
		Late.Id = 9001;
		Late.Time = First[60].Time + 0.01;
		Late.Kind = 0;
		Append(Model, Late);
		Append(Model, Second);
		Model.UpdatePathfindingIssues(Analysis, 10);
		TestEqual(TEXT("A pathfind before the last analyzed one starts over"), Analysis.GetFullUpdates(), uint64(2));
		TestEqual(TEXT("The restart analyzes every pathfind"), Analysis.GetAnalyzedQueryCount(), First.Num() + 1 + Second.Num());
		Append(Expected, First);
		Append(Expected, Late);
		Append(Expected, Second);
		TArray<FNavigationPathfindingIssue> ExpectedIssues;
		Expected.GetPathfindingIssues(ExpectedIssues, DBL_MAX, 10);
		TestTrue(TEXT("Issues after a late insert equal a full analysis"), AreEqual(Analysis.GetIssues(), ExpectedIssues));
	}
	else if (Parameters == TEXT("AnalysisReplacedRecord"))
	{
		FNavigationEventReadModel Model;
		FNavigationEventReadModel Expected;
		FNavigationPathfindingIssueAnalysis Analysis;
		Append(Model, First);
		Model.UpdatePathfindingIssues(Analysis, 10);
		FSpec Replaced = First[10];
		Replaced.Kind = (Replaced.Kind + 1) % 3;
		Append(Model, Replaced);
		Model.UpdatePathfindingIssues(Analysis, 10);
		TestEqual(TEXT("A replaced record starts over"), Analysis.GetFullUpdates(), uint64(2));
		TArray<FSpec> Changed = First;
		Changed[10] = Replaced;
		Append(Expected, Changed);
		TArray<FNavigationPathfindingIssue> ExpectedIssues;
		Expected.GetPathfindingIssues(ExpectedIssues, DBL_MAX, 10);
		TestTrue(TEXT("Issues after a replaced record equal a full analysis"), AreEqual(Analysis.GetIssues(), ExpectedIssues));
	}
	else if (Parameters == TEXT("AnalysisReset"))
	{
		FNavigationEventReadModel Model;
		FNavigationEventReadModel Expected;
		FNavigationPathfindingIssueAnalysis Analysis;
		Append(Model, First);
		Model.UpdatePathfindingIssues(Analysis, 10);
		Model.Reset();
		Append(Model, Second);
		Model.UpdatePathfindingIssues(Analysis, 10);
		TestEqual(TEXT("A reset starts over"), Analysis.GetFullUpdates(), uint64(2));
		TestEqual(TEXT("Nothing from before the reset remains"), Analysis.GetAnalyzedQueryCount(), Second.Num());
		Append(Expected, Second);
		TArray<FNavigationPathfindingIssue> ExpectedIssues;
		Expected.GetPathfindingIssues(ExpectedIssues, DBL_MAX, 10);
		TestTrue(TEXT("Issues after a reset equal a full analysis"), AreEqual(Analysis.GetIssues(), ExpectedIssues));
		Model.UpdatePathfindingIssues(Analysis, 11);
		TestEqual(TEXT("Another world starts over"), Analysis.GetFullUpdates(), uint64(3));
		TestTrue(TEXT("The other world has no issues"), Analysis.GetIssues().IsEmpty());
	}
	else
	{
		const bool bLateInsert = Parameters == TEXT("ViewModelLateInsert");
		FNavigationEventReadModel Model;
		FNavigationEventReadModel Expected;
		FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
		FNavigationPathfindingViewModel& ExpectedView = Expected.GetPathfindingViewModel();
		FSpec Late = Third[0];
		Late.Id = 9001;
		Late.Time = First[60].Time + 0.01;
		Late.Kind = 0;
		const auto Compare = [this, &View, &ExpectedView](const TCHAR* Stage)
		{
			View.Refresh();
			ExpectedView.Refresh();
			TArray<FNavigationPathfindingViewModel::FQueryPtr> Queries;
			TArray<FNavigationPathfindingViewModel::FQueryPtr> ExpectedQueries;
			FNavigationPathfindingScope Scope;
			Scope.WorldId = 10;
			View.ReadQueries(Scope, Queries);
			ExpectedView.ReadQueries(Scope, ExpectedQueries);
			TestTrue(*FString::Printf(TEXT("%s: queries equal a fresh index"), Stage), GetIds(Queries) == GetIds(ExpectedQueries));
			for (const double End : {0., 3., 9.5, 16., DBL_MAX})
			{
				Scope.End = End;
				const FNavigationPathfindingCounts Counts = View.CountQueries(Scope);
				const FNavigationPathfindingCounts ExpectedCounts = ExpectedView.CountQueries(Scope);
				TestTrue(*FString::Printf(TEXT("%s: counts through %.1f equal a fresh index"), Stage, End),
					Counts.Queries == ExpectedCounts.Queries && Counts.Failed == ExpectedCounts.Failed
					&& Counts.Partial == ExpectedCounts.Partial);
			}

			Scope.End = DBL_MAX;
			TestEqual(*FString::Printf(TEXT("%s: owner rows equal a fresh index"), Stage), View.Owners.Num(), ExpectedView.Owners.Num());
			for (int32 Index = 0; Index < FMath::Min(View.Owners.Num(), ExpectedView.Owners.Num()); ++Index)
			{
				TestTrue(*FString::Printf(TEXT("%s: owner row %d equals a fresh index"), Stage, Index),
					View.Owners[Index]->OwnerId == ExpectedView.Owners[Index]->OwnerId
					&& View.Owners[Index]->QueryCount == ExpectedView.Owners[Index]->QueryCount);
			}

			for (const TPair<double, double>& Range : {TPair<double, double>(-DBL_MAX, DBL_MAX), TPair<double, double>(4., 9.),
				TPair<double, double>(12., 13.5), TPair<double, double>(30., 40.)})
			{
				Scope.Begin = Range.Key;
				Scope.End = Range.Value;
				TArray<FNavigationPathfindingIssue> Issues;
				TArray<FNavigationPathfindingIssue> ExpectedIssues;
				View.ReadIssues(Scope, Issues);
				ExpectedView.ReadIssues(Scope, ExpectedIssues);
				TestTrue(*FString::Printf(TEXT("%s: issues in %.1f to %.1f equal a fresh index"), Stage, Range.Key, Range.Value),
					AreEqual(Issues, ExpectedIssues));
			}
		};

		Append(Model, First);
		Append(Expected, First);
		Compare(TEXT("first batch"));
		const uint64 Builds = View.IndexBuilds;
		Append(Model, Second);
		Append(Expected, Second);
		Compare(TEXT("second batch"));
		TestEqual(TEXT("The second batch is one index rebuild"), View.IndexBuilds, Builds + 1);
		if (bLateInsert)
		{
			Append(Model, Late);
			Append(Expected, Late);
			Compare(TEXT("late insert"));
		}

		Append(Model, Third);
		Append(Expected, Third);
		Compare(TEXT("third batch"));
		TArray<FNavigationPathfindingIssue> Issues;
		View.ReadIssues({}, Issues);
		TestTrue(TEXT("The history produces issues to compare"), !Issues.IsEmpty());
		Model.Reset();
		Expected.Reset();
		Append(Model, Third);
		Append(Expected, Third);
		Compare(TEXT("after reset"));
	}

	return !HasAnyErrors();
}

#endif
