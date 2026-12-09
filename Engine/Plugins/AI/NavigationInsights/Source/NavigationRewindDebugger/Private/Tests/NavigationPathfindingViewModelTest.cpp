// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingViewModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationTypes.h"
#include "IRewindDebugger.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "NavMesh/NavMeshPath.h"
#include "NavigationEventReadModel.h"

#include <cfloat>

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationPathfindingViewModelTest,
	"System.Navigation.Insights.Pathfinding.ViewModel",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

void FNavigationPathfindingViewModelTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	const TCHAR* Cases[] = {TEXT("Scope"), TEXT("Selection"), TEXT("Owners"), TEXT("Retention"), TEXT("Cache"), TEXT("Failure"),
		TEXT("PointFacts"), TEXT("SegmentFacts"), TEXT("PolygonFacts"), TEXT("EndpointFacts"),
		TEXT("LinkFacts"), TEXT("MissingFilterFacts"), TEXT("VirtualFilterFacts"), TEXT("QueryFacts"),
		TEXT("RejectedQueryFacts"), TEXT("UnknownLinkFacts"), TEXT("NoLinkFacts"),
		TEXT("FocusComplete"), TEXT("FocusPartial"), TEXT("FocusFailed"), TEXT("FocusOnePoint"), TEXT("PreviewIsolation"),
		TEXT("PreviewTransitions")};
	for (const TCHAR* Case : Cases)
	{
		OutNames.Add(Case);
		OutCommands.Add(Case);
	}
}

bool FNavigationPathfindingViewModelTest::RunTest(const FString& Parameters)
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
	FPathfindingIdentity Mesh;
	Mesh.Id = 20;
	Mesh.ObjectId = 900;
	Mesh.WorldId = 100;
	Model.PathfindingIdentities.Add(Mesh.Id, Mesh);
	for (uint64 Index = 1; Index <= 4; ++Index)
	{
		FPathfindingRecord Query;
		Query.Id = Index;
		Query.OwnerId = Index == 3 ? 0 : 10;
		Query.WorldId = Index == 4 ? 200 : 100;
		Query.NavDataId = Index == 3 ? 0 : 20;
		Query.RecordingTime = static_cast<double>(Index);
		Query.DurationSeconds = 0.002;
		Query.Result = static_cast<uint8>(Index == 2 ? ENavigationQueryResult::Fail : ENavigationQueryResult::Success);
		Query.bPartial = Index == 2;
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
		Model.AppendNavigationEvent(Event);
	}

	FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
	if (Parameters == TEXT("PreviewTransitions"))
	{
		const int32 PointerOwner = 0;
		const int32 FocusOwner = 0;
		const FNavigationPathfindingTarget First{View.MakeKey(1)};
		const FNavigationPathfindingTarget Second{View.MakeKey(2)};
		View.UpdatePreview(First, &PointerOwner);
		const uint64 FirstRevision = View.HoverRevision;
		View.UpdatePreview(First, &PointerOwner);
		TestEqual(TEXT("Stationary pointer preserves rendering revision"), View.HoverRevision, FirstRevision);
		View.UpdatePreview(Second, &PointerOwner);
		TestEqual(TEXT("Pointer moves directly to its replacement"), View.HoverRevision, FirstRevision + 1);
		TestTrue(TEXT("Replacement target is visible"), View.HoveredItem == Second);
		View.UpdatePreview({}, &FocusOwner);
		TestTrue(TEXT("Another pointer cannot clear this preview"), View.HoveredItem == Second);
		View.SetFocusedPreview(First, &FocusOwner);
		View.UpdatePreview(Second, &PointerOwner);
		View.UpdatePreview({}, &PointerOwner);
		TestTrue(TEXT("Pointer leave restores the focused row"), View.HoveredItem == First);
		const uint64 FocusRevision = View.HoverRevision;
		View.UpdatePreview({}, &PointerOwner);
		TestEqual(TEXT("Repeated leave preserves focused preview"), View.HoverRevision, FocusRevision);
		View.ClearFocusedPreview(First, &FocusOwner);
		View.UpdatePreview(Second, &PointerOwner);
		View.UpdatePreview({}, &PointerOwner);
		TestEqual(TEXT("Pointer leave without focus clears preview"), View.HoveredItem.Query.QueryId, uint64(0));

		return !HasAnyErrors();
	}

	if (Parameters.StartsWith(TEXT("Focus")))
	{
		FPathfindingRecord Query;
		Query.Start = FVector(-1000., -1000., -1000.);
		Query.End = FVector(1000., 1000., 1000.);
		Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
		Query.bPartial = Parameters == TEXT("FocusPartial");
		Query.Points = {{FVector(2000., 20., 30.)}, {FVector(100., 2000., 300.)}};
		if (Parameters == TEXT("FocusFailed"))
		{
			Query.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
			Query.Points.Reset();
		}
		else if (Parameters == TEXT("FocusOnePoint"))
		{
			Query.Points.SetNum(1);
		}
		const FBox Bounds = View.GetFocusBounds(Query);
		if (Query.Points.IsEmpty())
		{
			TestEqual(TEXT("No returned geometry frames requested endpoints"), Bounds, FBox(Query.Start, Query.End).ExpandBy(50.));
		}
		else
		{
			FBox Returned(Query.Start, Query.End);
			for (const FPathfindingPoint& Point : Query.Points)
			{
				Returned += Point.Location;
			}
			TestEqual(TEXT("Returned geometry determines camera bounds"), Bounds, Returned.ExpandBy(50.));
			TestTrue(TEXT("One-point geometry has positive camera extent"), Bounds.GetExtent().GetMin() >= 50.);
			TestTrue(TEXT("Requested destination remains inside focus bounds"), Bounds.IsInsideOrOn(Query.End));
		}
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("PreviewIsolation"))
	{
		View.SelectQuery(View.MakeKey(1), false);
		const FNavigationPathfindingQueryKey Pin = View.SelectedQuery;
		const RewindDebugger::FObjectId MeshBefore = Model.SelectedObjectId;
		const uint64 SelectionBefore = View.SelectionRevision;
		const uint64 StateBefore = Model.StateModel.GetRevision();
		IRewindDebugger* const Debugger = IRewindDebugger::Instance();
		const double CursorBefore = Debugger ? Debugger->GetScrubTime() : 0.;
		const FNavigationPathfindingTarget Preview{View.MakeKey(2)};
		TestTrue(TEXT("Retained pathfind can be previewed"), View.PreviewItem(Preview));
		TestTrue(TEXT("Preview preserves pin"), View.SelectedQuery == Pin);
		TestTrue(TEXT("Preview preserves selected navigation mesh"), Model.SelectedObjectId == MeshBefore);
		TestEqual(TEXT("Preview does not publish a selection change"), View.SelectionRevision, SelectionBefore);
		TestEqual(TEXT("Preview does not append cursor state"), Model.StateModel.GetRevision(), StateBefore);
		if (Debugger)
		{
			TestEqual(TEXT("Preview does not seek the cursor"), Debugger->GetScrubTime(), CursorBefore);
		}
		View.ClearPreview({View.MakeKey(3)});
		TestTrue(TEXT("An unrelated leave cannot clear the preview"), View.HoveredItem == Preview);
		View.ClearPreview(Preview);
		TestEqual(TEXT("Leave clears preview"), View.HoveredItem.Query.QueryId, uint64(0));
		const int32 FirstOwner = 0;
		const int32 SecondOwner = 0;
		View.PreviewItem(Preview, &FirstOwner);
		View.PreviewItem(Preview, &SecondOwner);
		View.ClearPreview(Preview, &FirstOwner);
		TestTrue(TEXT("The old source cannot clear another source's identical preview"), View.HoveredItem == Preview);
		View.ClearPreview(Preview, &SecondOwner);
		TestEqual(TEXT("The current source can clear its preview"), View.HoveredItem.Query.QueryId, uint64(0));
		return !HasAnyErrors();
	}
	if (Parameters.EndsWith(TEXT("Facts")))
	{
		FPathfindingRecord Query;
		Query.Id = 50;
		Query.Points = {{FVector::ZeroVector, 100, 0, 3}, {FVector(100., 0., 0.), 101, 0, 0x00010004}};
		Query.Diagnostics.Corridor = {100, 101};
		Query.Diagnostics.CorridorAreas = {4, 5};
		Query.Diagnostics.Extent = FVector(10., 20., 30.);
		if (Parameters == TEXT("RejectedQueryFacts"))
		{
			Query.Kind = EPathfindingRecordKind::RejectedAttempt;
			Query.RejectionReason = ENavigationPathfindingRejectionReason::NoNavigationSystem;
			Query.Start = FVector(25., 50., 75.);
			Query.End = FVector(100., 200., 300.);
			Query.Points.Reset();
			Query.Diagnostics = {};
		}
		else if (Parameters == TEXT("UnknownLinkFacts"))
		{
			Query.Points[0].Flags = RECAST_STRAIGHTPATH_OFFMESH_CONNECTION;
		}
		else if (Parameters == TEXT("LinkFacts"))
		{
			Query.Points[0].Link = 900;
		}
		else if (Parameters == TEXT("VirtualFilterFacts"))
		{
			Query.NavDataId = 20;
			Query.FilterId = 99;
			Query.RecordingTime = 5.;
			TSharedRef<UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe> Filter =
				MakeShared<UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>();
			Filter->bHasRecastFilter = true;
			Filter->bIsVirtualFilter = true;
			Filter->AreaCosts[5] = 8.f;
			Filter->EnteringCosts[5] = 3.f;
			Model.PathfindingFilters.Add(99, Filter);
			TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
			Polygons->PolyRefBase = 998;
			Polygons->Areas = {4, 5};
			Polygons->Flags = {1, 2};
			FNavigationStateEvent Snapshot;
			Snapshot.Kind = ENavigationRecordKind::Tiles;
			Snapshot.NavDataId = 900;
			Snapshot.Time = 4.9;
			Snapshot.SetPolygons(Polygons);
			Model.StateModel.Append(Snapshot);
			FNavigationStateEvent Window;
			Window.Kind = ENavigationRecordKind::ViewerWindow;
			Window.NavDataId = 900;
			Window.Time = 4.9;
			Window.GetOrAddRarePayload().ViewerId = 1;
			Model.StateModel.Append(Window);
		}
		Model.PathfindingQueries.Add(50, MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Query));
		++Model.PathfindingRevision;
		++Model.Revision;
		View.Refresh();
		FNavigationPathfindingTarget Target{View.MakeKey(50)};
		Target.Kind = Parameters == TEXT("PointFacts") ? ENavigationPathfindingTargetKind::Point :
			Parameters == TEXT("QueryFacts") || Parameters == TEXT("RejectedQueryFacts") ? ENavigationPathfindingTargetKind::Query :
			Parameters == TEXT("SegmentFacts") || Parameters == TEXT("UnknownLinkFacts") || Parameters == TEXT("NoLinkFacts") ?
				ENavigationPathfindingTargetKind::Segment :
			Parameters == TEXT("LinkFacts") ? ENavigationPathfindingTargetKind::Link :
			Parameters == TEXT("EndpointFacts") ? ENavigationPathfindingTargetKind::EndExtent : ENavigationPathfindingTargetKind::Polygon;
		Target.Index = Parameters == TEXT("PointFacts") ? 1 : 0;
		Target.ItemId = 100;
		if (Parameters == TEXT("LinkFacts") || Parameters == TEXT("VirtualFilterFacts"))
		{
			Target.ItemId = Parameters == TEXT("LinkFacts") ? 900 : 999;
		}
		const FNavigationPathfindingItemDetails Details = View.ReadItemDetails(Target);
		const auto FindRow = [&Details](const TCHAR* Label)
		{
			return Details.Rows.FindByPredicate([Label](const FNavigationPathfindingDetailRow& Row)
			{
				return Row.Label.ToString() == Label;
			});
		};
		if (Parameters == TEXT("RejectedQueryFacts"))
		{
			TestNull(TEXT("Rejected request omits duplicate unavailable settings"), FindRow(TEXT("Agent settings")));
			TestNull(TEXT("Rejected request has no invented filter settings"), FindRow(TEXT("Filter id")));
			TestNull(TEXT("Rejected requests omit the duplicate partial status"), FindRow(TEXT("Partial")));
			for (const TCHAR* Label : {TEXT("Returned path length"), TEXT("Path cost")})
			{
				const FNavigationPathfindingDetailRow* const Row = FindRow(Label);
				TestTrue(TEXT("Rejected path measurements remain unrecorded"),
					Row && Row->Value.ToString() == TEXT("Not recorded"));
			}

			TestNotNull(TEXT("The recorded rejection reason remains available"), FindRow(TEXT("Cause")));
			TestEqual(TEXT("Rejected attempts retain both requested endpoints"), Details.Rows.FilterByPredicate(
				[](const FNavigationPathfindingDetailRow& Row)
				{
					return Row.Target.Kind == ENavigationPathfindingTargetKind::RequestedStart
						|| Row.Target.Kind == ENavigationPathfindingTargetKind::RequestedEnd;
				}).Num(), 2);
			for (const FNavigationPathfindingDetailRow& Row : Details.Rows)
			{
				if (Row.Target.Kind == ENavigationPathfindingTargetKind::RequestedStart
					|| Row.Target.Kind == ENavigationPathfindingTargetKind::RequestedEnd)
				{
					TestTrue(TEXT("Rejected endpoints remain selectable and focusable"), Row.bSelect && Row.Bounds.IsValid);
				}
			}

			Target.Kind = ENavigationPathfindingTargetKind::StartExtent;
			const FNavigationPathfindingItemDetails Extent = View.ReadItemDetails(Target);
			TestTrue(TEXT("Rejected attempts do not invent a projection extent"), Extent.Rows.ContainsByPredicate(
				[](const FNavigationPathfindingDetailRow& Row)
				{
					return Row.Label.ToString() == TEXT("Projection half-extents")
						&& Row.Value.ToString() == TEXT("Not recorded");
				}));
		}
		else if (Parameters == TEXT("UnknownLinkFacts") || Parameters == TEXT("NoLinkFacts"))
		{
			const FNavigationPathfindingDetailRow* const Row = FindRow(TEXT("Link"));
			if (Parameters == TEXT("NoLinkFacts"))
			{
				TestNull(TEXT("Ordinary segments omit an absent link"), Row);
			}
			else
			{
				TestTrue(TEXT("Unidentified links retain meaning without navigation"),
					Row && Row->Value.ToString() == TEXT("Off-mesh link (id not recorded)") && !Row->bSelect);
			}
		}
		else if (Parameters == TEXT("PointFacts"))
		{
			const FNavigationPathfindingDetailRow* const Flags = FindRow(TEXT("Packed point flags"));
			TestNull(TEXT("Returned endpoint omits packed flags from the UI"), Flags);
			const FNavigationPathfindingViewModel::FQueryPtr RecordedQuery = View.FindQuery(Target.Query);
			if (TestTrue(TEXT("The view retains the recorded endpoint"), RecordedQuery.IsValid() && RecordedQuery->Points.IsValidIndex(1)))
			{
				TestEqual(TEXT("Recorded point preserves upper area flags"), RecordedQuery->Points[1].Flags, uint32(0x10004));
			}
			TestEqual(TEXT("Filter flags retain their lower-bit formatting"),
				FNavigationPathfindingViewModel::GetFlagsText(7).ToString(), FString(TEXT("0x7")));
			TestTrue(TEXT("Returned endpoint has its own polygon target"),
				Details.Rows.ContainsByPredicate([](const FNavigationPathfindingDetailRow& Row)
				{
					return Row.Label.ToString() == TEXT("Position");
				}));
			TestNotNull(TEXT("Returned endpoint has a truthful role"), FindRow(TEXT("Position")));
		}
		else if (Parameters == TEXT("QueryFacts"))
		{
			const FNavigationPathfindingDetailRow* const Radius = FindRow(TEXT("Agent radius"));
			const FNavigationPathfindingDetailRow* const Partial = FindRow(TEXT("Allow partial"));
			TestTrue(TEXT("Engine queries retain measured zero values"), Radius && Radius->Value.ToString() == TEXT("0 cm"));
			TestTrue(TEXT("Engine queries retain recorded false settings"), Partial && Partial->Value.ToString() == TEXT("No"));
			for (ENavigationPathfindingTargetKind Kind : {
				ENavigationPathfindingTargetKind::RequestedStart, ENavigationPathfindingTargetKind::RequestedEnd})
			{
				const TArray<FNavigationPathfindingDetailRow> Endpoints = Details.Rows.FilterByPredicate(
					[Kind](const FNavigationPathfindingDetailRow& Row)
					{
						return Row.Target.Kind == Kind;
					});
				if (TestEqual(TEXT("A query lists each requested endpoint once"), Endpoints.Num(), 1))
				{
					TestEqual(TEXT("Requested endpoints belong to the Endpoints section"),
						Endpoints[0].Section, ENavigationPathfindingDetailSection::Endpoints);
					TestTrue(TEXT("The retained endpoint keeps Select and Focus"),
						Endpoints[0].bSelect && Endpoints[0].Bounds.IsValid);
				}
			}
		}
		else if (Parameters == TEXT("SegmentFacts"))
		{
			const FNavigationPathfindingDetailRow* const Cost = FindRow(TEXT("Path cost"));
			TestTrue(TEXT("Missing segment costs never divide total cost"),
				Cost && Cost->Value.ToString() == TEXT("Not recorded"));
			TestTrue(TEXT("Crossed polygon rows expose this segment's area"),
				!Details.Polygons.IsEmpty() && Details.Polygons[0].Area.ToString() == TEXT("4"));
			TestEqual(TEXT("Both segment points expose Select and Focus"),
				Details.Rows.FilterByPredicate([](const FNavigationPathfindingDetailRow& Row)
				{
					return Row.bSelect && Row.Bounds.IsValid && Row.Target.Kind == ENavigationPathfindingTargetKind::Point;
				}).Num(), 2);
		}
		else if (Parameters == TEXT("PolygonFacts") || Parameters == TEXT("MissingFilterFacts"))
		{
			TestTrue(TEXT("Recorded membership survives absent geometry"),
				!Details.Polygons.IsEmpty() && Details.Polygons[0].CorridorIndex.ToString() == TEXT("0"));
			TestTrue(TEXT("Missing costs stay unknown"),
				!Details.Polygons.IsEmpty() && Details.Polygons[0].TravelCost.ToString() == TEXT("Unknown"));
			Target.ItemId = 999;
			const FNavigationPathfindingItemDetails Outside = View.ReadItemDetails(Target);
			TestTrue(TEXT("Nonmembership never claims rejection"),
				!Outside.Polygons.IsEmpty() &&
				Outside.Polygons[0].Flags.ToString().Contains(TEXT("Outside corridor")) &&
				!Outside.Polygons[0].Flags.ToString().Contains(TEXT("Excluded by filter")));
		}
		else if (Parameters == TEXT("LinkFacts"))
		{
			TestTrue(TEXT("Used link retains recorded membership"),
				!Details.Polygons.IsEmpty() && Details.Polygons[0].Target.ItemId == 900 &&
				Details.Polygons[0].CorridorIndex.ToString() == TEXT("0"));
			auto LastRowValue = [](const FNavigationPathfindingItemDetails& ItemDetails)
			{
				const FNavigationPathfindingDetailRow* const Direction = ItemDetails.Rows.FindByPredicate([](const FNavigationPathfindingDetailRow& Row)
				{
					return Row.Label.ToString() == TEXT("Recorded link direction");
				});
				return Direction ? Direction->Value.ToString() : FString();
			};
			TestEqual(TEXT("Missing direction stays explicit"),
				LastRowValue(Details), FString(TEXT("Link direction not recorded.")));
			Query.NavDataId = 20;
			Query.RecordingTime = 5.;
			Model.PathfindingQueries[50] = MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Query);
			TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
			FNavigationRecordedLink Link;
			Link.Id = 901;
			Link.Start = FVector::ZeroVector;
			Link.End = FVector(100., 0., 0.);
			Link.bValidStart = true;
			Link.bValidEnd = true;
			Link.bBidirectional = true;
			Polygons->Links.Add(Link);
			Link.Id = 902;
			Link.bBidirectional = false;
			Polygons->Links.Add(Link);
			FNavigationStateEvent Snapshot;
			Snapshot.Kind = ENavigationRecordKind::Tiles;
			Snapshot.NavDataId = 900;
			Snapshot.Time = 4.9;
			Snapshot.SetPolygons(Polygons);
			Model.StateModel.Append(Snapshot);
			FNavigationStateEvent Window;
			Window.Kind = ENavigationRecordKind::ViewerWindow;
			Window.NavDataId = 900;
			Window.Time = 4.9;
			Window.GetOrAddRarePayload().ViewerId = 1;
			Model.StateModel.Append(Window);
			++Model.PathfindingRevision;
			View.Refresh();
			Target.ItemId = 901;
			TestEqual(TEXT("Off-path link direction works without a pin"),
				LastRowValue(View.ReadItemDetails(Target)), FString(TEXT("Both ways")));
			View.SelectQuery(View.MakeKey(1), false);
			Target.ItemId = 902;
			TestEqual(TEXT("Off-path one-way link reports its own direction with another pin"),
				LastRowValue(View.ReadItemDetails(Target)), FString(TEXT("One way")));
			Link.Start += FVector(0., 100., 0.);
			Link.End += FVector(0., 100., 0.);
			Polygons = MakeShared<FNavigationTilePolygons>(*Polygons);
			Polygons->Links.Add(Link);
			Snapshot.Time = 4.95;
			Snapshot.SetPolygons(Polygons);
			Model.StateModel.Append(Snapshot);
			TestEqual(TEXT("Shared off-path link ids leave direction unknown"),
				LastRowValue(View.ReadItemDetails(Target)), FString(TEXT("Link direction not recorded.")));
			const FNavigationPathfindingItemDetails Ambiguous = View.ReadItemDetails(Target);
			TestTrue(TEXT("Shared link ids leave corridor membership unknown"),
				!Ambiguous.Polygons.IsEmpty()
				&& Ambiguous.Polygons[0].CorridorIndex.ToString() == TEXT("Unknown")
				&& !Ambiguous.Polygons[0].Flags.ToString().Contains(TEXT("Outside corridor")));
		}
		else if (Parameters == TEXT("VirtualFilterFacts"))
		{
			TestTrue(TEXT("Outside polygon exposes its historical area and costs"),
				!Details.Polygons.IsEmpty() && Details.Polygons[0].Area.ToString() == TEXT("5") &&
				Details.Polygons[0].TravelCost.ToString() == TEXT("8.00") &&
				Details.Polygons[0].EnteringCost.ToString() == TEXT("3.00"));
			TestTrue(TEXT("Virtual predicate exclusion stays unknown"),
				!Model.ExplainPathfindingItem(Query.Id, Target.ItemId,
					ENavigationPathfindingItemKind::Polygon).ExcludedByFilter.IsSet());
			TestTrue(TEXT("The UI omits unknown filter exclusion without inventing exclusion"),
				!Details.Polygons.IsEmpty() &&
				!Details.Polygons[0].Flags.ToString().Contains(TEXT("Excluded by filter")) &&
				!Details.Polygons[0].Flags.ToString().Contains(TEXT("Filter exclusion unknown")));
		}
		else
		{
			TestNotNull(TEXT("Projection extents are labeled half-extents"), FindRow(TEXT("Projection half-extents")));
			TestTrue(TEXT("Each endpoint has a recorded Select target and Focus bounds"),
				Details.Rows.ContainsByPredicate([](const FNavigationPathfindingDetailRow& Row)
				{
					return Row.bSelect && Row.Bounds.IsValid &&
						Row.Target.Kind == ENavigationPathfindingTargetKind::RequestedEnd;
				}));
		}

		return !HasAnyErrors();
	}
	if (Parameters == TEXT("Scope"))
	{
		FNavigationPathfindingScope Scope;
		Scope.WorldId = 100;
		Scope.NavmeshObjectId = 900;
		Scope.End = 2.;
		const FNavigationPathfindingCounts Counts = View.CountQueries(Scope);
		TestEqual(TEXT("Only this world and native mesh through cursor"), Counts.Queries, uint64(2));
		TestEqual(TEXT("Failed count is independent"), Counts.Failed, uint64(1));
		TestEqual(TEXT("Partial count overlaps failed"), Counts.Partial, uint64(1));
		Scope.NavmeshObjectId = 20;
		TestEqual(TEXT("Recorder mesh ID is never treated as native ID"), View.CountQueries(Scope).Queries, uint64(0));
		Scope.NavmeshObjectId = 0;
		Scope.End = 3.;
		Scope.OwnerIds.Add(0);
		TestEqual(TEXT("Explicit Unowned includes no-navdata pathfind"), View.CountQueries(Scope).Queries, uint64(1));
	}
	else if (Parameters == TEXT("Selection"))
	{
		Model.bHoverPinned = true;
		Model.HoveredPolygon.NavDataId = 900;
		TestTrue(TEXT("Exact retained pathfind pins"), View.SelectQuery(View.MakeKey(2), false));
		View.FocusOwner(Model.GetSessionGeneration(), uint64(0));
		TestTrue(TEXT("Multiple aliases retain their full owner filter"), View.FocusOwners(Model.GetSessionGeneration(), {0, 10}));
		TestTrue(TEXT("Multiple owners are distinct from an all-owner filter"), !View.FocusedOwner.IsSet()
			&& View.FocusedOwners.Contains(0) && View.FocusedOwners.Contains(10) && View.FocusedOwners.Num() == 2);
		View.FocusOwner(Model.GetSessionGeneration(), uint64(0));
		TestTrue(TEXT("Selecting one owner replaces the alias filter"), View.FocusedOwners.Contains(0) && View.FocusedOwners.Num() == 1);
		TestEqual(TEXT("Owner focus preserves explicit pathfind"), Model.SelectedPathfindingQueryId, uint64(2));
		FNavigationPathfindingQueryKey Stale = View.MakeKey(1);
		++Stale.SessionGeneration;
		TestFalse(TEXT("A stale action cannot change selection"), View.SelectQuery(Stale, false));
		TestEqual(TEXT("Rejecting a stale action preserves selection"), Model.SelectedPathfindingQueryId, uint64(2));
		View.ClearSelectedQuery();
		TestTrue(TEXT("Pathfind unpin preserves navmesh item pin"), Model.bHoverPinned);
		TestEqual(TEXT("Item identity is preserved"), Model.HoveredPolygon.NavDataId, uint64(900));
	}
	else if (Parameters == TEXT("Owners"))
	{
		TArray<uint64> Owners;
		View.ReadOwners(900, Owners);
		TestEqual(TEXT("One recorded owner belongs to native mesh"), Owners.Num(), 1);
		View.ReadOwners(0, Owners);
		TestTrue(TEXT("No-navmesh pathfind keeps Unowned"), Owners.Contains(0));
		TestTrue(TEXT("Unknown nonzero owner says its name was not recorded"),
			View.GetOwnerLabel(10).ToString().Contains(TEXT("Owner name not recorded")));
		TestEqual(TEXT("Zero is Unowned"), View.GetOwnerLabel(0).ToString(), FString(TEXT("Unowned")));
		TestEqual(TEXT("Ids print without digit grouping"), FNavigationPathfindingViewModel::GetIdText(1234567).ToString(), FString(TEXT("1234567")));
		TestFalse(TEXT("Owner labels keep ids in tooltips only"), View.GetOwnerLabel(1234567).ToString().Contains(TEXT("1234567")));
	}
	else if (Parameters == TEXT("Retention"))
	{
		const FNavigationPathfindingQueryKey Key = View.MakeKey(1);
		View.SelectQuery(Key, false);
		Model.PathfindingQueries.Remove(1);
		++Model.PathfindingRevision;
		Model.SelectedPathfindingQueryId = 0;
		++Model.Revision;
		View.Refresh();
		TestEqual(TEXT("Evicted pin remains identifiable for unavailable banner"), View.SelectedQuery.QueryId, uint64(1));
		TestFalse(TEXT("Evicted pin never resolves another pathfind"), View.FindQuery(Key).IsValid());
		Model.Reset();
		View.Refresh();
		TestEqual(TEXT("Session reset clears pin"), View.SelectedQuery.QueryId, uint64(0));
	}
	else if (Parameters == TEXT("Cache"))
	{
		const uint64 Builds = View.IndexBuilds;
		for (int32 Index = 0; Index < 100; ++Index)
		{
			View.Refresh();
			View.CountQueries({});
		}
		TestEqual(TEXT("Unchanged refreshes never rebuild history index"), View.IndexBuilds, Builds);
	}
	else if (Parameters == TEXT("Failure"))
	{
		FPathfindingRecord Query;
		Query.bPartial = true;
		TestTrue(TEXT("Partial alone keeps cause unknown"), View.GetFailureText(Query).ToString().Contains(TEXT("Cause not recorded")));
		Query.Diagnostics.Stage = ENavigationPathfindingStage::EndProjection;
		TestTrue(TEXT("Projection has a recorded failure reason"), View.GetFailureText(Query).ToString().Contains(TEXT("Destination not on the navmesh")));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationStructuredPathfindDetailsTest,
	"System.Navigation.Insights.UI.RequestAndPathRowsKeepInteractiveEndpointsAndFilterFormatting",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationStructuredPathfindDetailsTest::RunTest(const FString& Parameters)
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
	using ESection = ENavigationPathfindingDetailSection;
	using EKind = ENavigationPathfindingTargetKind;
	FNavigationEventReadModel Model;
	FPathfindingRecord Record;
	Record.Id = 1;
	Record.WorldId = 10;
	Record.Start = FVector::ZeroVector;
	Record.End = FVector(300., 0., 0.);
	Record.Points = {{FVector(10., 0., 0.), 100}, {FVector(250., 0., 0.), 101}};
	Record.Result = static_cast<uint8>(ENavigationQueryResult::Success);
	Record.FilterId = 9;
	UE::Navigation::FPathfindingFilterSnapshot Filter;
	Filter.IncludeFlags = 0xFFED;
	Filter.MaxSearchNodes = 64;
	Model.PathfindingFilters.Add(9,
		MakeShared<UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>(Filter));
	Record.CostLimit = FLT_MAX;
	Record.Diagnostics.Corridor = {100, 101};
	Record.Diagnostics.CorridorAreas = {4, 5};
	Model.PathfindingQueries.Add(1, MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Record));
	++Model.PathfindingRevision;
	++Model.Revision;
	FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
	const FNavigationPathfindingQueryKey Key = View.MakeKey(1);
	const FNavigationPathfindingItemDetails Details = View.ReadItemDetails({Key});
	const auto FindRow = [&Details](ESection Section, const TCHAR* Label)
	{
		return Details.Rows.FindByPredicate([Section, Label](const FNavigationPathfindingDetailRow& Row)
		{
			return Row.Section == Section && Row.Label.ToString() == Label;
		});
	};
	for (const TCHAR* Label : {TEXT("Filter"), TEXT("Agent radius"), TEXT("Agent height"), TEXT("Require navigable end")})
	{
		TestNotNull(TEXT("Engine settings remain in their disclosure"), FindRow(ESection::EngineRequest, Label));
		TestNull(TEXT("Engine settings stay out of creator inputs"), FindRow(ESection::Request, Label));
	}

	for (const TCHAR* Label : {TEXT("Allow partial")})
	{
		TestNotNull(TEXT("Creator settings remain in Request"), FindRow(ESection::Request, Label));
	}

	for (const TCHAR* Label : {TEXT("Returned path length"), TEXT("Path cost"), TEXT("Solve time"), TEXT("Nodes used"), TEXT("Detour"), TEXT("Route areas")})
	{
		TestNotNull(TEXT("Path retains the result summary"), FindRow(ESection::Path, Label));
	}

	for (const TCHAR* Label : {TEXT("Raw engine result"), TEXT("Partial"), TEXT("Outcome"), TEXT("Recorded at"), TEXT("Cost limit"), TEXT("Filter id"), TEXT("Node budget")})
	{
		TestFalse(TEXT("UI omits duplicate and empty engine rows"), Details.Rows.ContainsByPredicate([Label](const FNavigationPathfindingDetailRow& Row)
		{
			return Row.Label.ToString() == Label;
		}));
	}

	TestNull(TEXT("Request flags stay out of Path results"), FindRow(ESection::Path, TEXT("Include flags")));
	TestNull(TEXT("Solve time stays out of the Request"), FindRow(ESection::Request, TEXT("Solve time")));
	TestEqual(TEXT("Requested and returned endpoints each expose Select and Focus"),
		Details.Rows.FilterByPredicate([](const FNavigationPathfindingDetailRow& Row)
		{
			return Row.Section == ESection::Endpoints && Row.bSelect && Row.Bounds.IsValid;
		}).Num(), 4);
	const FNavigationPathfindingItemDetails Endpoint = View.ReadItemDetails({Key, EKind::Point, 101, 1});
	TestEqual(TEXT("Endpoint cards expose only their requested counterpart"),
		Endpoint.Rows.FilterByPredicate([](const FNavigationPathfindingDetailRow& Row)
		{
			return Row.bSelect && Row.Bounds.IsValid;
		}).Num(), 1);
	const FNavigationPathfindingDetailRow* const ReturnedEnd = FindRow(ESection::Endpoints, TEXT("Returned end"));
	TestTrue(TEXT("Returned end selects the actual last point and reports the requested-end difference"),
		ReturnedEnd && ReturnedEnd->Target.Kind == EKind::Point && ReturnedEnd->Target.Index == 1 &&
		ReturnedEnd->Value.ToString().Contains(TEXT("X 250.0")));
	Record.bPartial = true;
	Model.PathfindingQueries[1] = MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Record);
	++Model.PathfindingRevision;
	++Model.Revision;
	const FNavigationPathfindingItemDetails Gap = View.ReadItemDetails({Key, EKind::DestinationGap});
	const FNavigationPathfindingDetailRow* const GapEnd = Gap.Rows.FindByPredicate(
		[](const FNavigationPathfindingDetailRow& Row)
		{
			return Row.Label.ToString() == TEXT("Returned end");
		});
	TestTrue(TEXT("Gap identifies the returned point rather than comparing it to itself"),
		GapEnd && GapEnd->Value.ToString().Contains(TEXT("X 250.0")) && GapEnd->Target.Index == 1);
	TestEqual(TEXT("FLT_MAX cost limit displays No cost limit"), View.GetCostLimitText(FLT_MAX).ToString(), FString(TEXT("No cost limit")));
	TestEqual(TEXT("DBL_MAX cost limit displays No cost limit"), View.GetCostLimitText(DBL_MAX).ToString(), FString(TEXT("No cost limit")));
	TestEqual(TEXT("Finite cost limit shares two-decimal cost precision"),
		View.GetCostLimitText(123.).ToString(), FString(TEXT("123.00")));
	TestEqual(TEXT("Include flags use ungrouped hex and population count"),
		View.GetFlagsText(0xFFED).ToString(), FString(TEXT("0xFFED")));
	TestEqual(TEXT("Empty flags remain explicit"), View.GetFlagsText(0).ToString(), FString(TEXT("0x0")));
	const FNavigationPathfindingItemDetails Segment = View.ReadItemDetails({Key, EKind::Segment, 0, 0});
	TestEqual(TEXT("Every crossed polygon has one table row"), Segment.Polygons.Num(), 2);
	if (TestEqual(TEXT("Polygon table retains corridor order"), Segment.Polygons.Num(), 2))
	{
		TestEqual(TEXT("First polygon keeps its Select target"), Segment.Polygons[0].Target.ItemId, uint64(100));
		TestEqual(TEXT("Second polygon keeps its area column"), Segment.Polygons[1].Area.ToString(), FString(TEXT("5")));
	}

	for (const FNavigationPathfindingDetailRow& Row : Details.Rows)
	{
		TestFalse(TEXT("Structured facts contain no multiline sentence blobs"), Row.Value.ToString().Contains(TEXT("\n")));
	}

	Record.Diagnostics.Corridor.Reset();
	Record.Diagnostics.CorridorAreas.Reset();
	for (uint64 PolygonIndex = 0; PolygonIndex < 35; ++PolygonIndex)
	{
		Record.Diagnostics.Corridor.Add(100 + PolygonIndex);
		Record.Diagnostics.CorridorAreas.Add(4);
	}

	Record.Points.Last().Polygon = 134;
	Model.PathfindingQueries[1] = MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Record);
	++Model.PathfindingRevision;
	++Model.Revision;
	const FNavigationPathfindingItemDetails LongSegment = View.ReadItemDetails({Key, EKind::Segment, 0, 0});
	TestEqual(TEXT("Long segments retain an interactive table row for every crossed polygon"),
		LongSegment.Polygons.Num(), 35);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationReturnedEndpointComparisonTest,
	"System.Navigation.Insights.UI.ReturnedEndpointCounterpartsComparePositionsWithoutHidingTheirOwnCoordinates",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationReturnedEndpointComparisonTest::RunTest(const FString& Parameters)
{
	FInternationalization& Internationalization = FInternationalization::Get();
	FInternationalization::FCultureStateSnapshot PreviousCulture;
	Internationalization.BackupCultureState(PreviousCulture);
	ON_SCOPE_EXIT
	{
		Internationalization.RestoreCultureState(PreviousCulture);
	};
	Internationalization.SetCurrentCulture(TEXT("en-US"));

	using namespace UE::Navigation;
	using EKind = ENavigationPathfindingTargetKind;
	for (const double Offset : {0., 0.5, 2.})
	{
		FNavigationEventReadModel Model;
		FPathfindingRecord Record;
		Record.Id = 1;
		Record.WorldId = 10;
		Record.Start = FVector(100., 0., 0.);
		Record.End = FVector(300., 0., 0.);
		Record.bPartial = true;
		Record.Points = {{Record.Start + FVector(Offset, 0., 0.), 100},
			{Record.End + FVector(Offset, 0., 0.), 101}};
		Model.PathfindingQueries.Add(1, MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Record));
		++Model.PathfindingRevision;
		++Model.Revision;
		FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
		const FNavigationPathfindingQueryKey Key = View.MakeKey(1);
		for (const int32 Index : {0, 1})
		{
			const FNavigationPathfindingItemDetails Details = View.ReadItemDetails({Key, EKind::Point, uint64(100 + Index), Index});
			const FNavigationPathfindingDetailRow* const Counterpart = Details.Rows.FindByPredicate(
				[](const FNavigationPathfindingDetailRow& Row)
				{
					return Row.Target.Kind == EKind::RequestedStart || Row.Target.Kind == EKind::RequestedEnd;
				});
			if (TestNotNull(TEXT("Returned endpoints retain their requested counterpart"), Counterpart))
			{
				const FString Value = Counterpart->Value.ToString();
				if (Offset == 0.)
				{
					TestEqual(TEXT("Identical counterpart uses Same position"), Value, FString(TEXT("Same position")));
				}
				else if (Offset == 0.5)
				{
					TestEqual(TEXT("Sub-centimeter counterpart names the tolerance"), Value, FString(TEXT("Within 1 cm")));
				}
				else
				{
					TestTrue(TEXT("Distinct counterpart keeps coordinates"), Value.Contains(TEXT("X ")));
				}
			}
			const FNavigationPathfindingDetailRow* const Position = Details.Rows.FindByPredicate(
				[](const FNavigationPathfindingDetailRow& Row)
				{
					return Row.Label.ToString() == TEXT("Position");
				});
			TestTrue(TEXT("An endpoint's own position always keeps coordinates"),
				Position && Position->Value.ToString().Contains(TEXT("X ")));
		}
		for (const EKind Kind : {EKind::StartExtent, EKind::EndExtent, EKind::DestinationGap})
		{
			const FNavigationPathfindingItemDetails Details = View.ReadItemDetails({Key, Kind});
			const EKind EndpointKind = Kind == EKind::StartExtent ? EKind::RequestedStart : EKind::RequestedEnd;
			const FNavigationPathfindingDetailRow* const Endpoint = Details.Rows.FindByPredicate(
				[EndpointKind](const FNavigationPathfindingDetailRow& Row)
				{
					return Row.Target.Kind == EndpointKind;
				});
			if (TestNotNull(TEXT("Extent and gap details retain the requested endpoint"), Endpoint))
			{
				TestTrue(TEXT("Extent centers and gap destinations keep coordinates"),
					Endpoint->Value.ToString().Contains(TEXT("X ")));
			}
		}
	}
	return !HasAnyErrors();
}

#endif
