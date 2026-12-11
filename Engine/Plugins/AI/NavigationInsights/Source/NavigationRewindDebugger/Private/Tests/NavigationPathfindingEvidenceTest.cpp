// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingViewModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationTypes.h"
#include "Detour/DetourStatus.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Internationalization/Internationalization.h"
#include "NavigationEventReadModel.h"
#include "NavigationPathfindingTrace.h"
#include "NavigationTilesTrace.h"
#include "SNavigationViewportOverlay.h"
#include "Trace/DataStream.h"
#include "TraceServices/AnalyzerFactories.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationPathfindingEvidenceTest,
	"System.Navigation.Insights.Pathfinding.Evidence",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

void FNavigationPathfindingEvidenceTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	for (const TCHAR* Case : {TEXT("IssueTime"), TEXT("IssueScopes"), TEXT("DirtyLinks"), TEXT("LargeHistory"),
		TEXT("LateMeshIssues"), TEXT("MetadataBeforeRefresh"), TEXT("NewestIssues"),
		TEXT("RecordedNodeLimitWithResetCounters"), TEXT("RepeatedFailureWork"), TEXT("BoundaryClusterWork")})
	{
		OutNames.Add(Case);
		OutCommands.Add(Case);
	}
}

bool FNavigationPathfindingEvidenceTest::RunTest(const FString& Parameters)
{
	FInternationalization& Internationalization = FInternationalization::Get();
	FInternationalization::FCultureStateSnapshot CultureState;
	Internationalization.BackupCultureState(CultureState);
	ON_SCOPE_EXIT
	{
		Internationalization.RestoreCultureState(CultureState);
	};
	Internationalization.SetCurrentCulture(TEXT("en-US"));
	using namespace UE::Navigation;
	FNavigationEventReadModel Model;
	const auto Append = [&Model](uint64 Id, double Time, bool bFailed, uint64 NavDataId = 8, uint64 WorldId = 10)
	{
		FPathfindingRecord Query;
		Query.Id = Id;
		Query.OwnerId = 7;
		Query.WorldId = WorldId;
		Query.NavDataId = NavDataId;
		Query.RecordingTime = Time;
		Query.Result = static_cast<uint8>(bFailed ? ENavigationQueryResult::Fail : ENavigationQueryResult::Success);
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Time;
		Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
		Model.AppendNavigationEvent(Event);
	};
	if (Parameters == TEXT("BoundaryClusterWork"))
	{
		for (const int32 Count : {1024, 4096})
		{
			Model.Reset();
			for (int32 Index = 0; Index < Count * 2; ++Index)
			{
				FPathfindingRecord Query;
				Query.Id = Index + 1;
				Query.OwnerId = 7;
				Query.RecordingTime = 1. + Index * 0.00001;
				Query.bPartial = Index >= Count;
				Query.bAllowPartial = Query.bPartial;
				Query.Result = static_cast<uint8>(Query.bPartial ? ENavigationQueryResult::Success : ENavigationQueryResult::Fail);
				if (!Query.bPartial)
				{
					const double Angle = 2. * UE_DOUBLE_PI * Index / Count;
					const double Radius = FNavigationPathfindingThresholds::EndpointTolerance + 1.e-9;
					Query.Start = FVector(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius, 0.);
				}

				FNavigationStateEvent Event;
				Event.Kind = ENavigationRecordKind::Pathfind;
				Event.Time = Query.RecordingTime;
				Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
				Model.AppendNavigationEvent(Event);
			}

			TArray<FNavigationPathfindingIssue> Issues;
			uint64 Visits = 0;
			const double StartSeconds = FPlatformTime::Seconds();
			Model.GetPathfindingIssues(Issues, DBL_MAX, 0, 0, &Visits);
			const double Seconds = FPlatformTime::Seconds() - StartSeconds;
			AddInfo(FString::Printf(TEXT("BoundaryCluster hard_records=%d partial_probes=%d visits=%llu seconds=%.6f"),
				Count, Count, Visits, Seconds));
			TestTrue(TEXT("Repeated negative boundary probes perform bounded candidate work"),
				Visits < uint64(Count) * 128);
			TestTrue(TEXT("Boundary clusters retain the allowed partial information card"),
				Issues.ContainsByPredicate([Count](const FNavigationPathfindingIssue& Issue)
				{
					return Issue.Rule == ENavigationPathfindingIssueRule::RepeatedFailure
						&& Issue.Severity == ENavigationPathfindingIssueSeverity::Information
						&& Issue.QueryIds.Contains(uint64(Count + 3));
				}));
			FPathfindingRecord MatchingHardFailure;
			MatchingHardFailure.Id = Count * 2 + 1;
			MatchingHardFailure.OwnerId = 7;
			MatchingHardFailure.RecordingTime = 1.2;
			MatchingHardFailure.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
			FNavigationStateEvent Event;
			Event.Kind = ENavigationRecordKind::Pathfind;
			Event.Time = MatchingHardFailure.RecordingTime;
			Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(MatchingHardFailure)));
			Model.AppendNavigationEvent(Event);
			Model.GetPathfindingIssues(Issues, DBL_MAX, 0, 0, &Visits);
			TestTrue(TEXT("An admitted hard failure invalidates the exact negative boundary probe"),
				Issues.ContainsByPredicate([Count](const FNavigationPathfindingIssue& Issue)
				{
					return Issue.Rule == ENavigationPathfindingIssueRule::RepeatedFailure
						&& Issue.Severity == ENavigationPathfindingIssueSeverity::Information
						&& Issue.QueryIds.Contains(uint64(Count * 2 + 1));
				}));
		}

		return !HasAnyErrors();
	}
	if (Parameters == TEXT("RepeatedFailureWork"))
	{
		for (uint64 OwnerId : {uint64(7), uint64(8)})
		{
			for (uint64 Index = 0; Index < 10000; ++Index)
			{
				FPathfindingRecord Query;
				Query.Id = OwnerId * 10000 + Index;
				Query.OwnerId = OwnerId;
				Query.RecordingTime = 1. + Index * 0.00001;
				Query.Result = static_cast<uint8>(OwnerId == 7 ? ENavigationQueryResult::Fail :
					ENavigationQueryResult::Success);
				Query.bPartial = OwnerId == 8;
				Query.bAllowPartial = OwnerId == 8;
				FNavigationStateEvent Event;
				Event.Kind = ENavigationRecordKind::Pathfind;
				Event.Time = Query.RecordingTime;
				Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
				Model.AppendNavigationEvent(Event);
			}
		}

		TArray<FNavigationPathfindingIssue> Issues;
		uint64 Visits = 0;
		Model.GetPathfindingIssues(Issues, DBL_MAX, 0, 0, &Visits);
		int32 HardFailureCount = 0;
		int32 PartialFailureCount = 0;
		for (const FNavigationPathfindingIssue& Issue : Issues)
		{
			if (Issue.Rule == ENavigationPathfindingIssueRule::RepeatedFailure)
			{
				TestTrue(TEXT("Every repeated failure is an information hint"),
					Issue.Severity == ENavigationPathfindingIssueSeverity::Information);
				TestTrue(TEXT("Repeated failures have no advice"), Issue.Advice.IsEmpty());
				HardFailureCount += Issue.OwnerId == 7;
				PartialFailureCount += Issue.OwnerId == 8;
			}
		}

		TestEqual(TEXT("Hard failures emit one information card during cooldown"), HardFailureCount, 1);
		TestEqual(TEXT("Allowed partial failures emit one information card during cooldown"), PartialFailureCount, 1);
		TestTrue(TEXT("Matching bursts perform bounded endpoint comparisons"), Visits < 100000);
		FPathfindingRecord HardFailure;
		HardFailure.Id = 999999;
		HardFailure.OwnerId = 8;
		HardFailure.RecordingTime = 1.2;
		HardFailure.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = HardFailure.RecordingTime;
		Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(HardFailure)));
		Model.AppendNavigationEvent(Event);
		Model.GetPathfindingIssues(Issues, DBL_MAX, 0, 0, &Visits);
		TestTrue(TEXT("A hard failure retains an information hint for its burst"),
			Issues.ContainsByPredicate([](const FNavigationPathfindingIssue& Issue)
			{
				return Issue.Rule == ENavigationPathfindingIssueRule::RepeatedFailure && Issue.OwnerId == 8
					&& Issue.Severity == ENavigationPathfindingIssueSeverity::Information
					&& Issue.QueryIds.Contains(uint64(999999));
			}));
		TestTrue(TEXT("The new burst still performs bounded endpoint comparisons"), Visits < 100000);
		Model.Reset();
		for (uint64 Index = 0; Index < 20000; ++Index)
		{
			FPathfindingRecord Query;
			Query.Id = Index + 1;
			Query.OwnerId = 7;
			Query.RecordingTime = 1. + Index * 0.00001;
			const bool bPartial = Index >= 10000;
			Query.Start = bPartial ? FVector(24. + (Index - 10000) * 0.00001, 24., 24.) :
				FVector(Index * 0.00001, 0., 0.);
			Query.End = FVector(Index * 0.00001, 0., 0.);
			Query.Result = static_cast<uint8>(bPartial ? ENavigationQueryResult::Success : ENavigationQueryResult::Fail);
			Query.bPartial = bPartial;
			Query.bAllowPartial = bPartial;
			Event.Time = Query.RecordingTime;
			Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
			Model.AppendNavigationEvent(Event);
		}

		Visits = 0;
		Model.GetPathfindingIssues(Issues, DBL_MAX, 0, 0, &Visits);
		TestTrue(TEXT("Nonmatching hard failures in the same endpoint cell do not cause quadratic cooldown scans"),
			Visits < 100000);
		FPathfindingRecord MatchingHardFailure;
		MatchingHardFailure.Id = 20001;
		MatchingHardFailure.OwnerId = 7;
		MatchingHardFailure.RecordingTime = 1.3;
		MatchingHardFailure.Start = FVector(24., 24., 24.);
		MatchingHardFailure.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
		Event.Time = MatchingHardFailure.RecordingTime;
		Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(MatchingHardFailure)));
		Model.AppendNavigationEvent(Event);
		Model.GetPathfindingIssues(Issues, DBL_MAX, 0, 0, &Visits);
		TestTrue(TEXT("A new hard failure invalidates the negative endpoint probe"),
			Issues.ContainsByPredicate([](const FNavigationPathfindingIssue& Issue)
			{
				return Issue.Rule == ENavigationPathfindingIssueRule::RepeatedFailure
					&& Issue.DetectionTime >= 1.3 && Issue.Severity == ENavigationPathfindingIssueSeverity::Information;
			}));
		Model.Reset();
		for (uint64 Index = 0; Index < 20000; ++Index)
		{
			FPathfindingRecord Query;
			Query.Id = Index + 1;
			Query.OwnerId = 7;
			Query.RecordingTime = 1. + Index * 0.00001;
			const bool bPartial = Index >= 10000;
			Query.Start = bPartial ? FVector::ZeroVector : FVector(20., 20., 0.);
			Query.Result = static_cast<uint8>(bPartial ? ENavigationQueryResult::Success : ENavigationQueryResult::Fail);
			Query.bPartial = bPartial;
			Query.bAllowPartial = bPartial;
			Event.Time = Query.RecordingTime;
			Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
			Model.AppendNavigationEvent(Event);
		}

		Visits = 0;
		Model.GetPathfindingIssues(Issues, DBL_MAX, 0, 0, &Visits);
		TestTrue(TEXT("Exact negative endpoints avoid rescanning a hard failure near their probe cell"),
			Visits < 100000);
	}
	else if (Parameters == TEXT("RecordedNodeLimitWithResetCounters"))
	{
		FPathfindingRecord Query;
		Query.Id = 1;
		Query.FilterId = 9;
		Query.bPartial = true;
		Query.Kind = EPathfindingRecordKind::EngineQuery;
		Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
		Query.Diagnostics.Stage = ENavigationPathfindingStage::Complete;
		Query.Diagnostics.bOutOfNodes = true;
		Query.Diagnostics.Status = DT_SUCCESS | DT_PARTIAL_RESULT | DT_OUT_OF_NODES;
		TArray<uint8> Bytes;
		EncodePathfindingRecord(Query, Bytes);
		FPathfindingRecord Decoded;
		if (!TestTrue(TEXT("Recorded search-limit evidence survives the real trace codec"),
			DecodePathfindingRecord(Bytes, Decoded)))
		{
			return false;
		}

		UE::Navigation::FPathfindingFilterSnapshot Filter;
		Filter.bHasRecastFilter = true;
		Filter.MaxSearchNodes = 64;
		Model.PathfindingFilters.Add(9,
			MakeShared<UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>(Filter));
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Decoded)));
		Model.AppendNavigationEvent(Event);
		FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
		TArray<FNavigationPathfindingIssue> Issues;
		View.ReadIssues({}, Issues);
		if (TestEqual(TEXT("Explicit exhausted status produces one search-limit issue"), Issues.Num(), 1))
		{
			TestTrue(TEXT("Partial result retains its recorded search-limit cause"),
				Issues[0].Rule == ENavigationPathfindingIssueRule::OutOfNodes);
			TestEqual(TEXT("Reset counters are omitted while the recorded budget stays visible"),
				View.GetIssueReason(Issues[0]).ToString(),
				FString(TEXT("The search reached its 64-node budget; nodes used were not recorded.")));
		}
	}
	else if (Parameters == TEXT("MetadataBeforeRefresh"))
	{
		const TSharedRef<TraceServices::IAnalysisSession> Session = TraceServices::CreateAnalysisSession(0, TEXT("NavigationMetadataBeforeRefresh"), nullptr).ToSharedRef();
		const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
		Session->AddProvider("NavigationTilesProvider", Provider, Provider);
		{
			TraceServices::FProviderEditScopeLock Edit(*Provider);
			Provider->AppendPathfindingAsync({7, 8, 200, 0.2, 44, ENavigationPathfindingAsyncStage::Solve});
			FPathfindingInvalidation Invalidation;
			Invalidation.NavDataId = 8;
			Invalidation.PathId = 12;
			Invalidation.Revision = 1;
			Invalidation.RecordingTime = 0.3;
			Provider->AppendPathfindingInvalidation(MoveTemp(Invalidation));
			Provider->AppendPathfindingIdentity({8, 80, 10, 0, TEXT("Mesh")});
		}
		Model.SetSession(Session);
		Model.Refresh(Session, Model.GetSessionGeneration());
		int32 ResolvedRows = 0;
		for (const TSharedPtr<FNavigationEventRow>& Row : Model.GetEvents())
		{
			if (Row->Kind == ENavigationRecordKind::PathAsync || Row->Kind == ENavigationRecordKind::PathInvalidated)
			{
				++ResolvedRows;
				TestEqual(TEXT("Identity arriving before ingestion resolves asynchronous and invalidation rows"),
					Row->ObjectId.GetMainId(), uint64(80));
			}
		}
		TestEqual(TEXT("Both events are ingested after their identity"), ResolvedRows, 2);
	}
	else if (Parameters == TEXT("LateMeshIssues"))
	{
		for (uint64 Id = 1; Id <= 3; ++Id)
		{
			FPathfindingRecord Query;
			Query.Id = Id;
			Query.OwnerId = 7;
			Query.WorldId = 10;
			Query.Kind = EPathfindingRecordKind::RejectedAttempt;
			Query.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
			Query.RecordingTime = static_cast<double>(Id) / 10.;
			FNavigationStateEvent Event;
			Event.Kind = ENavigationRecordKind::Pathfind;
			Event.Time = Query.RecordingTime;
			Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
			Model.AppendNavigationEvent(Event);
		}
		FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
		FNavigationPathfindingScope Scope;
		Scope.WorldId = 10;
		Scope.NavmeshObjectId = 80;
		TArray<FNavigationPathfindingIssue> Issues;
		View.ReadIssues(Scope, Issues);
		TestTrue(TEXT("An unresolved mesh cannot classify world-level rejected attempts"), Issues.IsEmpty());
		Model.AddMesh({RewindDebugger::FObjectId(80), 10, TEXT("Mesh")});
		View.Refresh();
		View.ReadIssues(Scope, Issues);
		TestTrue(TEXT("A mesh scope leaves out rejected attempts that name no navmesh, as the counts and rows do"),
			Issues.IsEmpty());
		FNavigationPathfindingScope AllMeshes;
		AllMeshes.WorldId = 10;
		View.ReadIssues(AllMeshes, Issues);
		TestFalse(TEXT("The all-navmeshes scope keeps the rejected-attempt issue after mesh metadata registers"),
			Issues.IsEmpty());
		Model.AddMesh({RewindDebugger::FObjectId(80), 11, TEXT("Mesh")});
		View.Refresh();
		View.ReadIssues(Scope, Issues);
		TestTrue(TEXT("Updating mesh world metadata keeps the mesh scope empty"), Issues.IsEmpty());
	}
	else if (Parameters == TEXT("NewestIssues"))
	{
		for (uint64 Id = 1; Id <= 40; ++Id)
		{
			FPathfindingRecord Query;
			Query.Id = Id;
			Query.RecordingTime = static_cast<double>(Id);
			Query.bStartNotNavigable = true;
			Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
			FNavigationStateEvent Event;
			Event.Time = Query.RecordingTime;
			Event.Kind = ENavigationRecordKind::Pathfind;
			Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
			Model.AppendNavigationEvent(Event);
		}
		TArray<FNavigationPathfindingIssue> Issues;
		Model.GetPathfindingViewModel().ReadIssues({}, Issues);
		if (TestEqual(TEXT("Each endpoint failure supplies its issue"), Issues.Num(), 40))
		{
			TestEqual(TEXT("The first card contains the latest warning"), Issues[0].DetectionTime, 40.);
			TestEqual(TEXT("The 32-card limit retains the newest 32 warnings"), Issues[31].DetectionTime, 9.);
		}
	}
	else if (Parameters == TEXT("IssueTime"))
	{
		Append(1, 1., true);
		Append(2, 1.5, true);
		Append(3, 2., true);
		FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
		FNavigationPathfindingScope Scope;
		Scope.WorldId = 10;
		Scope.End = 1.9;
		TArray<FNavigationPathfindingIssue> Issues;
		View.ReadIssues(Scope, Issues);
		TestTrue(TEXT("Future repetition cannot leak into earlier cursor"), Issues.IsEmpty());
		Scope.End = 2.;
		View.ReadIssues(Scope, Issues);
		if (TestEqual(TEXT("Third failure creates one grouped issue"), Issues.Num(), 1))
		{
			TestEqual(TEXT("Issue carries actual detection time"), Issues[0].DetectionTime, 2.);
		}

		Scope.WorldId = 11;
		View.ReadIssues(Scope, Issues);
		TestTrue(TEXT("Another world cannot see this grouped issue"), Issues.IsEmpty());
		TestEqual(TEXT("Each world scope analyzes once and cursor moves reuse it"), View.IssueBuilds, uint64(2));
	}
	else if (Parameters == TEXT("IssueScopes"))
	{
		Model.PathfindingIdentities.Add(8, {8, 80, 10});
		Model.PathfindingIdentities.Add(9, {9, 90, 10});
		Append(1, 1., true, 8, 10);
		Append(2, 1.5, true, 9, 10);
		Append(3, 2., true, 8, 11);
		FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
		FNavigationPathfindingScope Scope;
		Scope.WorldId = 10;
		Scope.NavmeshObjectId = 80;
		TArray<FNavigationPathfindingIssue> Issues;
		View.ReadIssues(Scope, Issues);
		TestTrue(TEXT("World and mesh scope cannot combine unrelated failure evidence"), Issues.IsEmpty());
		Append(4, 2.1, true, 8, 10);
		Append(5, 2.2, true, 8, 10);
		View.Refresh();
		View.ReadIssues(Scope, Issues);
		if (TestEqual(TEXT("Three failures on the same world and mesh form one issue"), Issues.Num(), 1))
		{
			TestTrue(TEXT("Grouped evidence contains only the scoped pathfind IDs"), Issues[0].QueryIds == TArray<uint64>({1, 4, 5}));
		}

		const uint64 Builds = View.IssueBuilds;
		Scope.NavmeshObjectId = 90;
		View.ReadIssues(Scope, Issues);
		TestTrue(TEXT("Another mesh keeps its independent issue history"), Issues.IsEmpty());
		Scope.NavmeshObjectId = 80;
		View.ReadIssues(Scope, Issues);
		TestEqual(TEXT("Alternating dock and viewport scopes reuse both cached analyses"), View.IssueBuilds, Builds + 1);
	}
	else if (Parameters == TEXT("DirtyLinks"))
	{
		const TSharedRef<TraceServices::IAnalysisSession> Session = TraceServices::CreateAnalysisSession(0, TEXT("NavigationPathfindingEvidence"), nullptr).ToSharedRef();
		const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
		Session->AddProvider("NavigationTilesProvider", Provider, Provider);
		{
			TraceServices::FProviderEditScopeLock Edit(*Provider);
			Provider->AppendPathfindingIdentity({8, 80, 10, 0, TEXT("Mesh")});
			FPathfindingRecord Query;
			Query.Id = 1;
			Query.NavDataId = 8;
			Query.WorldId = 10;
			Query.PathId = 20;
			Query.Revision = 1;
			Query.RecordingTime = 1.;
			Query.Points = {{FVector::ZeroVector, 100, 0, 0}, {FVector(100., 0., 0.), 101, 0, 0}};
			Provider->AppendPathfinding(Query);
			FNavigationStateEvent Dirty;
			Dirty.NavDataId = 80;
			Dirty.Time = 2.;
			Dirty.Kind = ENavigationRecordKind::Dirty;
			FNavigationStateEventDirtyPayload& DirtyPayload = Dirty.GetOrAddDirtyPayload();
			DirtyPayload.Source = TEXT("Door");
			Dirty.Message = TEXT("Dirty: source=Door min_x=40 min_y=-5 min_z=-5 max_x=60 max_y=5 max_z=5");
			Dirty.SetBounds(FBox(FVector(40., -5., -5.), FVector(60., 5., 5.)));
			DirtyPayload.MarkedTiles = {FIntPoint(1, 2)};
			Provider->Append(Dirty);
			Dirty.Time = 2.1;
			Dirty.DirtyPayload = MakeShared<FNavigationStateEventDirtyPayload, ESPMode::ThreadSafe>(DirtyPayload);
			Dirty.DirtyPayload->SourcePath = TEXT("/Recorded/OtherDoor");
			Provider->Append(Dirty);
			Dirty.NavDataId = 81;
			Provider->Append(Dirty);
			FPathfindingInvalidation Invalidation;
			Invalidation.NavDataId = 8;
			Invalidation.PathId = 20;
			Invalidation.Revision = 1;
			Invalidation.RecordingTime = 3.;
			Invalidation.Tiles = {{FIntPoint(1, 2), true}};
			Provider->AppendPathfindingInvalidation(Invalidation);
		}

		Model.SetSession(Session);
		Model.Refresh(Session, Model.GetSessionGeneration());
		FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
		TArray<FNavigationPathfindingDirtyRelationship> Relationships;
		View.ReadQueryDirty(View.MakeKey(1), 1.5, Relationships);
		TestTrue(TEXT("Future Dirty request is hidden"), Relationships.IsEmpty());
		View.ReadQueryDirty(View.MakeKey(1), 2.5, Relationships);
		TestEqual(TEXT("Both candidate overlaps exist before invalidation"), Relationships.Num(), 2);
		View.ReadQueryDirty(View.MakeKey(1), 3., Relationships);
		if (TestEqual(TEXT("Both candidates retain separate overlap and invalidation evidence"), Relationships.Num(), 4))
		{
			TestEqual(TEXT("Provider index includes preceding pathfind event"), Relationships[0].DirtyEventIndex, uint64(1));
			TestEqual(TEXT("Copied request time is authoritative"), Relationships[0].DirtyTime, 2.);
			TestEqual(TEXT("Recorded native mesh travels with the link"), Relationships[0].NavDataId, uint64(80));
			TSet<uint64> Requests;
			for (const FNavigationPathfindingDirtyRelationship& Relationship : Relationships)
			{
				Requests.Add(Relationship.DirtyEventIndex);
			}

			TestTrue(TEXT("Duplicate source names join by exact request index and exclude another mesh"),
				Requests.Num() == 2 && Requests.Contains(1) && Requests.Contains(2));
		}

		TestEqual(TEXT("Uncached issues cannot bound the evidence span"),
			View.GetNextEvidenceTime(View.MakeKey(1), 1.5), 1.5);
		TArray<FNavigationPathfindingIssue> NextIssues;
		View.ReadIssues({}, NextIssues);
		TestEqual(TEXT("The first Dirty request ends the span before it"),
			View.GetNextEvidenceTime(View.MakeKey(1), 1.5), 2.);
		TestEqual(TEXT("The invalidation ends the span after both requests"),
			View.GetNextEvidenceTime(View.MakeKey(1), 2.5), 3.);
		TestEqual(TEXT("No later evidence leaves the span open"),
			View.GetNextEvidenceTime(View.MakeKey(1), 3.5), DBL_MAX);
		View.ReadDirtyQueries(1, 3., Relationships);
		TestEqual(TEXT("Reverse lookup returns the same exact request"), Relationships.Num(), 2);
		View.ReadDirtyQueries(1, 2.5, Relationships);
		TestEqual(TEXT("Reverse lookup also hides future invalidation"), Relationships.Num(), 1);
		TestEqual(TEXT("Both directions are computed once per revision"), View.DirtyJoinBuilds, uint64(2));
		View.SelectQuery(View.MakeKey(1), false);
		TestTrue(TEXT("Related Dirty resolves its retained exact row"), View.OpenRelatedDirty(Model.GetSessionGeneration(), 1, false));
		TestEqual(TEXT("Opening Dirty preserves pathfind pin"), Model.SelectedPathfindingQueryId, uint64(1));
		TestFalse(TEXT("Stale Dirty action is rejected"), View.OpenRelatedDirty(Model.GetSessionGeneration() + 1, 1));
		{
			TraceServices::FProviderEditScopeLock Edit(*Provider);
			FPathfindingRecord Repath;
			Repath.Id = 2;
			Repath.NavDataId = 8;
			Repath.WorldId = 10;
			Repath.PathId = 20;
			Repath.Revision = 2;
			Repath.RecordingTime = 4.;
			Repath.RepathReason = ENavPathUpdateType::NavigationChanged;
			Provider->AppendPathfinding(Repath);
		}

		Model.Refresh(Session, Model.GetSessionGeneration());
		View.Refresh();
		TArray<FNavigationPathfindingRepathRow> Rows;
		View.ReadRepathRows(View.MakeKey(2), 4., Rows);
		int32 Overlaps = 0;
		int32 Invalidations = 0;
		for (const FNavigationPathfindingRepathRow& Row : Rows)
		{
			if (Row.Kind == ENavigationPathfindingRepathRowKind::Dirty)
			{
				TestTrue(TEXT("Repath Dirty actions retain exact provider IDs"), Row.DirtyEventIndex == 1 || Row.DirtyEventIndex == 2);
				Overlaps += Row.Text.ToString().Contains(View.GetRelationshipText(
					ENavigationPathfindingDirtyRelationship::OverlappedDirtyRequest).ToString()) ? 1 : 0;
				Invalidations += Row.Text.ToString().Contains(View.GetRelationshipText(
					ENavigationPathfindingDirtyRelationship::InvalidatedByTileUpdate).ToString()) ? 1 : 0;
			}
		}

		TestEqual(TEXT("Repath retains both overlapping candidates as overlaps"), Overlaps, 2);
		TestEqual(TEXT("Repath keeps invalidation evidence separate"), Invalidations, 2);
	}
	else
	{
		const double Begin = FPlatformTime::Seconds();
		for (uint64 Index = 1; Index <= 10000; ++Index)
		{
			Append(Index, static_cast<double>(Index) / 1000., false);
		}

		FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
		TArray<FNavigationPathfindingIssue> Issues;
		View.ReadIssues({}, Issues);
		const double Indexed = FPlatformTime::Seconds();
		const uint64 Builds = View.IndexBuilds;
		for (int32 Index = 0; Index < 100; ++Index)
		{
			View.Refresh();
			View.ReadIssues({}, Issues);
		}

		TestEqual(TEXT("Unchanged display never reindexes history"), View.IndexBuilds, Builds);
		TestEqual(TEXT("Unchanged display never repeats issue analysis"), View.IssueBuilds, uint64(1));
		FNavigationStateEvent Metric;
		Metric.Time = 10.;
		const double MetricValues[] = {1.};
		Metric.SetMetrics(MetricValues);
		Model.AppendNavigationEvent(Metric);
		View.Refresh();
		View.ReadIssues({}, Issues);
		TestEqual(TEXT("Unrelated navmesh metrics never reindex pathfind history"), View.IndexBuilds, Builds);
		TestEqual(TEXT("Unrelated navmesh metrics never repeat pathfind analysis"), View.IssueBuilds, uint64(1));
		Append(10001, 10.001, false);
		View.Refresh();
		View.ReadIssues({}, Issues);
		TestEqual(TEXT("Live append rebuilds once"), View.IndexBuilds, Builds + 1);
		TestEqual(TEXT("Live append refreshes analysis once"), View.IssueBuilds, uint64(2));
		AddInfo(FString::Printf(TEXT("PathfindingUIHistory pathfinds=10001 initial_ms=%.3f cached_100_and_append_ms=%.3f index_builds=%llu issue_builds=%llu"),
			(Indexed - Begin) * 1000., (FPlatformTime::Seconds() - Indexed) * 1000., View.IndexBuilds, View.IssueBuilds));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationLiveDirtyThrottleCatchUpTest,
	"System.Navigation.Insights.Pathfinding.LiveThrottleCatchesUpDirtyOnStop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationLiveDirtyThrottleCatchUpTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	struct AUTORTFM_ENABLE FLiveControlSession final : public TraceServices::IAnalysisSession
	{
		explicit FLiveControlSession(TSharedRef<TraceServices::IAnalysisSession> InInner)
			: Inner(MoveTemp(InInner))
		{
		}

		virtual void Stop(bool bAndWait = false) const override { Inner->Stop(bAndWait); }
		virtual void Wait() const override { Inner->Wait(); }
		virtual const TCHAR* GetName() const override { return Inner->GetName(); }
		virtual uint32 GetTraceId() const override { return Inner->GetTraceId(); }
		virtual bool IsAnalysisComplete() const override { return bComplete; }
		virtual double GetDurationSeconds() const override { return Inner->GetDurationSeconds(); }
		virtual void UpdateDurationSeconds(double Duration) override { Inner->UpdateDurationSeconds(Duration); }
		virtual double GetBaseDateTime() const override { return Inner->GetBaseDateTime(); }
		virtual void SetBaseDateTime(double InBaseDateTime) override { Inner->SetBaseDateTime(InBaseDateTime); }
		virtual uint32 GetMetadataCount() const override { return Inner->GetMetadataCount(); }
		virtual void EnumerateMetadata(TFunctionRef<void(const TraceServices::FTraceSessionMetadata&)> Callback) const override { Inner->EnumerateMetadata(Callback); }
		virtual void AddMetadata(FName InName, int64 InValue) override { Inner->AddMetadata(InName, InValue); }
		virtual void AddMetadata(FName InName, double InValue) override { Inner->AddMetadata(InName, InValue); }
		virtual void AddMetadata(FName InName, FString InValue) override { Inner->AddMetadata(InName, InValue); }
		virtual uint32 GetNumPendingMessages() const override { return Inner->GetNumPendingMessages(); }
		virtual TArray<TraceServices::FAnalysisMessage> DrainPendingMessages() override { return Inner->DrainPendingMessages(); }
		virtual void BeginRead() const override { Inner->BeginRead(); }
		virtual void EndRead() const override { Inner->EndRead(); }
		virtual void ReadAccessCheck() const override { Inner->ReadAccessCheck(); }
		virtual void BeginEdit() override { Inner->BeginEdit(); }
		virtual void EndEdit() override { Inner->EndEdit(); }
		virtual void WriteAccessCheck() override { Inner->WriteAccessCheck(); }
		virtual TraceServices::ILinearAllocator& GetLinearAllocator() override { return Inner->GetLinearAllocator(); }
		virtual TraceServices::IStringStore& GetStringStore() override { return Inner->GetStringStore(); }
		virtual const TCHAR* StoreString(const TCHAR* String) override { return Inner->StoreString(String); }
		virtual const TCHAR* StoreString(const FStringView& String) override { return Inner->StoreString(String); }
		virtual TraceServices::IAnalysisCache& GetCache() override { return Inner->GetCache(); }
		virtual void AddAnalyzer(UE::Trace::IAnalyzer* Analyzer) override { Inner->AddAnalyzer(Analyzer); }
		virtual void AddAnalyzer(TSharedRef<UE::Trace::IAnalyzer> Analyzer) override { Inner->AddAnalyzer(Analyzer); }
		virtual void AddProvider(const FName& Name, TSharedPtr<TraceServices::IProvider> Provider,
			TSharedPtr<TraceServices::IEditableProvider> EditableProvider = nullptr) override
		{
			Inner->AddProvider(Name, MoveTemp(Provider), MoveTemp(EditableProvider));
		}

		TSharedRef<TraceServices::IAnalysisSession> Inner;
		bool bComplete = false;

	private:
		virtual const TraceServices::IProvider* ReadProviderPrivate(const FName& Name) const override
		{
			return Inner->ReadProvider<TraceServices::IProvider>(Name);
		}
		virtual TraceServices::IEditableProvider* EditProviderPrivate(const FName& Name) override
		{
			return Inner->EditProvider<TraceServices::IEditableProvider>(Name);
		}
	};

	IConsoleVariable* const LiveRefreshVar = IConsoleManager::Get().FindConsoleVariable(TEXT("NavigationRewind.LiveIndexRefreshSeconds"));
	IConsoleVariable* const LiveCardRefreshVar = IConsoleManager::Get().FindConsoleVariable(TEXT("NavigationRewind.LiveCardRefreshSeconds"));
	const float PreviousLiveRefresh = LiveRefreshVar ? LiveRefreshVar->GetFloat() : 1.f;
	const float PreviousLiveCardRefresh = LiveCardRefreshVar ? LiveCardRefreshVar->GetFloat() : 2.f;
	ON_SCOPE_EXIT
	{
		if (LiveRefreshVar)
		{
			LiveRefreshVar->ReplaceCurrentPriorityAndTag(PreviousLiveRefresh);
		}
		if (LiveCardRefreshVar)
		{
			LiveCardRefreshVar->ReplaceCurrentPriorityAndTag(PreviousLiveCardRefresh);
		}
	};
	if (LiveRefreshVar)
	{
		LiveRefreshVar->ReplaceCurrentPriorityAndTag(60.f);
	}
	if (LiveCardRefreshVar)
	{
		LiveCardRefreshVar->ReplaceCurrentPriorityAndTag(0.f);
	}

	const TSharedRef<TraceServices::IAnalysisSession> BaseSession =
		TraceServices::CreateAnalysisSession(0, TEXT("NavigationLiveDirtyCatchUp"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
	BaseSession->AddProvider("NavigationTilesProvider", Provider, Provider);
	const TSharedRef<FLiveControlSession> Session = MakeShared<FLiveControlSession>(BaseSession);

	{
		TraceServices::FProviderEditScopeLock Edit(*Provider);
		Provider->AppendPathfindingIdentity({8, 80, 10, 0, TEXT("NavMesh")});
		FPathfindingRecord Query;
		Query.Id = 1;
		Query.NavDataId = 8;
		Query.WorldId = 10;
		Query.PathId = 20;
		Query.Revision = 1;
		Query.RecordingTime = 1.;
		Query.Points = {{FVector::ZeroVector, 100, 0, 0}, {FVector(100., 0., 0.), 101, 0, 0}};
		Provider->AppendPathfinding(Query);
	}

	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	Model->SetSession(Session);
	Model->Refresh(Session, Model->GetSessionGeneration());
	TestTrue(TEXT("Session starts live while recording is active"), Model->IsAnalysisLive());

	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	View.SelectQuery(View.MakeKey(1), false);
	FNavigationScopedCardExpansion ExpandCards(true);
	const TSharedRef<SNavigationViewportOverlay> Overlay = SNew(SNavigationViewportOverlay).Model(Model);
	Overlay->ShowQueryDetails();
	Overlay->UpdatePathfindInspector(TOptional<double>(5.));

	TArray<FNavigationPathfindingDirtyRelationship> Relationships;
	View.ReadQueryDirty(View.MakeKey(1), 5., Relationships);
	TestTrue(TEXT("No dirty relationships exist before the dirty event arrives"), Relationships.IsEmpty());
	const uint64 JoinBuildsBeforeDirty = View.DirtyJoinBuilds;
	const uint64 DirtyCacheRevisionBeforeDirty = View.DirtyCacheRevision;

	// Append a Dirty event while recording is still live and inside the live throttle window.
	{
		TraceServices::FProviderEditScopeLock Edit(*Provider);
		FNavigationStateEvent Dirty;
		Dirty.NavDataId = 80;
		Dirty.Time = 2.;
		Dirty.Kind = ENavigationRecordKind::Dirty;
		FNavigationStateEventDirtyPayload& DirtyPayload = Dirty.GetOrAddDirtyPayload();
		DirtyPayload.Source = TEXT("Door");
		Dirty.Message = TEXT("Dirty: source=Door min_x=40 min_y=-5 min_z=-5 max_x=60 max_y=5 max_z=5");
		Dirty.SetBounds(FBox(FVector(40., -5., -5.), FVector(60., 5., 5.)));
		DirtyPayload.MarkedTiles = {FIntPoint(1, 2)};
		Provider->Append(Dirty);
	}
	Model->Refresh(Session, Model->GetSessionGeneration());

	// While live inside the interval, Refresh() defers clearing the dirty relationship cache; updating the inspector
	// records Model->Revision against the still-stale cache.
	Overlay->UpdatePathfindInspector(TOptional<double>(5.));
	View.ReadQueryDirty(View.MakeKey(1), 5., Relationships);
	TestTrue(TEXT("Live throttle defers dirty relationship cache invalidation inside the interval"), Relationships.IsEmpty());
	TestEqual(TEXT("Deferred live refresh does not rebuild dirty joins inside the interval"),
		View.DirtyJoinBuilds, JoinBuildsBeforeDirty);
	TestEqual(TEXT("Deferred live refresh does not advance DirtyCacheRevision"),
		View.DirtyCacheRevision, DirtyCacheRevisionBeforeDirty);
	TestEqual(TEXT("Inspector keeps no dirty relationships while cache is deferred"),
		Overlay->TabPanels[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Dirty)]->GetChildren()->Num(), 0);

	// As soon as analysis stops being live, the very first UpdatePathfindInspector() must clear the stale cache,
	// advance DirtyCacheRevision, and rebuild the inspector even though Model->Revision did not change again.
	Session->bComplete = true;
	TestFalse(TEXT("Session reports not live after analysis completes"), Model->IsAnalysisLive());
	const uint64 ModelRevisionBeforeCatchUp = Model->Revision;
	Overlay->UpdatePathfindInspector(TOptional<double>(5.));
	TestEqual(TEXT("Model->Revision stayed unchanged across deferred catch-up"), Model->Revision, ModelRevisionBeforeCatchUp);
	TestEqual(TEXT("Catch-up advances DirtyCacheRevision"), View.DirtyCacheRevision, DirtyCacheRevisionBeforeDirty + 1);
	TestEqual(TEXT("Inspector refreshes dirty tab after deferred catch-up"),
		Overlay->TabPanels[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Dirty)]->GetChildren()->Num(), 1);
	View.ReadQueryDirty(View.MakeKey(1), 5., Relationships);
	TestEqual(TEXT("First Refresh after analysis stops catches up the deferred dirty relationship"), Relationships.Num(), 1);
	TestEqual(TEXT("Catch-up rebuilds dirty joins once"), View.DirtyJoinBuilds, JoinBuildsBeforeDirty + 1);

	return !HasAnyErrors();
}

#endif
