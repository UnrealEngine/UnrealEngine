// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNavigationViewportOverlay.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationTypes.h"
#include "Layout/Children.h"
#include "Misc/AutomationTest.h"
#include "NavigationEventReadModel.h"
#include "NavigationPathfindingAnalysis.h"
#include "NavigationPathfindingDrawData.h"
#include "NavigationPathfindingWidgets.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/RecastNavMesh.h"
#include "SNavigationPathfindingBrowser.h"
#include "Widgets/SWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Text/STextBlock.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingWidgetTest,
	"System.Navigation.Insights.Pathfinding.Widgets.QueryOnlyCard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingWidgetTest::RunTest(const FString& Parameters)
{
	TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	UE::Navigation::FPathfindingRecord Query;
	Query.Id = 42;
	Query.OwnerId = 7;
	Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
	FNavigationStateEvent Event;
	Event.Kind = ENavigationRecordKind::Pathfind;
	Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
	Model->AppendNavigationEvent(Event);
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	View.SelectQuery(View.MakeKey(42), false);
	FNavigationScopedCardExpansion ExpandCards(true);
	const TSharedRef<SNavigationViewportOverlay> Overlay = SNew(SNavigationViewportOverlay).Model(Model);
	Overlay->ShowQueryDetails();
	TArray<FString> Lines;
	Overlay->CollectPathfindingWidgetDiagnostics(Lines);
	const FString Joined = FString::Join(Lines, TEXT("\n"));
	TestTrue(TEXT("Pathfind-only card opens with no navmesh hit"), Joined.Contains(TEXT("mode=pathfind pathfind=42 item_pin=0 has_hit=0")));
	TestTrue(TEXT("Instantiated Pathfind tab is visible"), Joined.Contains(TEXT("pathfind_visible=1")));
	TestTrue(TEXT("Absent recorded owner name remains visible"),
		Overlay->GetPathfindingOwnerText().ToString().Contains(TEXT("Owner name not recorded")));
	for (const bool bLink : {false, true})
	{
		const TArray<SNavigationViewportOverlay::ECardTab> Tabs = SNavigationViewportOverlay::GetCardTabs(bLink, true, true);
		TestTrue(TEXT("Both polygon and link cards include Pathfind"), Tabs.Contains(SNavigationViewportOverlay::ECardTab::Pathfind));
		TestTrue(TEXT("Connections remain available"), Tabs.Contains(SNavigationViewportOverlay::ECardTab::Connections));
	}

	const TSharedRef<SNavigationPathfindingBrowser> Browser = SNew(SNavigationPathfindingBrowser).Model(Model);
	Browser->RangeBegin = 0.;
	Browser->RangeEnd = 1.;
	Browser->RefreshRows();
	TestEqual(TEXT("All result count covers the visible range"), Browser->ResultCounts[0], 1);
	TestEqual(TEXT("Complete result count covers the visible range"), Browser->ResultCounts[1], 1);
	TestEqual(TEXT("Partial result count covers the visible range"), Browser->ResultCounts[2], 0);
	TestEqual(TEXT("Failed result count covers the visible range"), Browser->ResultCounts[3], 0);
	const TSharedPtr<FNavigationPathfindingOwnerRow>* const Owner = Browser->Owners.FindByPredicate(
		[](const TSharedPtr<FNavigationPathfindingOwnerRow>& Candidate)
		{
			return Candidate->OwnerId == 7;
		});
	if (TestNotNull(TEXT("The owner selector contains the recorded owner"), Owner))
	{
		const TSharedPtr<FNavigationPathfindingOwnerRow> OwnerChoice = *Owner;
		Browser->OwnerSelector->SetSelectedItem(OwnerChoice);
		View.FocusOwner(Model->GetSessionGeneration(), uint64(8));
		Browser->OwnerSelector->SetSelectedItem(OwnerChoice);
		TestEqual(TEXT("Reselecting the old combo item restores an externally changed owner"), View.FocusedOwner.GetValue(), uint64(7));
		View.FocusOwner(Model->GetSessionGeneration(), {});
		Browser->RefreshRows();
	}

	Lines.Reset();
	Browser->CollectDiagnostics(Lines);
	TestTrue(TEXT("Recorded browser works without live objects or trace metadata"), Lines[0].Contains(TEXT("shown=1 total=1")));
	TestTrue(TEXT("Native object action is disabled without recorded metadata"), Lines[0].Contains(TEXT("open_object=0")));
	Model->AddMesh({RewindDebugger::FObjectId(301), 7, TEXT("SelectedWorldMesh")});
	Model->AddMesh({RewindDebugger::FObjectId(302), 8, TEXT("OtherWorldMesh")});
	// Rows read their source from the provider's decoded event.
	const auto MakeDoorEvent = [](uint64 NavDataId, double Time)
	{
		FNavigationStateEvent Recorded;
		Recorded.NavDataId = NavDataId;
		Recorded.Time = Time;
		Recorded.Message = TEXT("Dirty: source=Door min_x=0 min_y=0 min_z=0 max_x=1 max_y=1 max_z=1");
		return FNavigationStateEventRef(MakeShared<const FNavigationStateEvent, ESPMode::ThreadSafe>(
			FNavigationStateModel::DecodeRecordedEvent(MoveTemp(Recorded))));
	};
	for (uint64 Index = 1; Index <= 35; ++Index)
	{
		TSharedRef<FNavigationEventRow> Dirty = MakeShared<FNavigationEventRow>();
		Dirty->Kind = ENavigationRecordKind::Dirty;
		Dirty->ObjectId = RewindDebugger::FObjectId(301);
		Dirty->Event = MakeDoorEvent(301, static_cast<double>(Index) / 100.);
		Dirty->RecordingTime = static_cast<double>(Index) / 100.;
		Dirty->ProviderEventIndex = Index;
		Model->Events.Add(Dirty);
	}
	const uint64 JoinsBeforeMenu = View.DirtyJoinBuilds;
	const TSharedRef<SWidget> DirtyMenu = UE::Navigation::Rewind::MakeDirtyPathfindingMenu(Model, TEXT("Door"), 0, {}, 1., 0.);
	const auto ReadMenu = [](const TSharedRef<SWidget>& Menu, int32& OutScrollBoxes, int32& OutPageChildren)
	{
		OutScrollBoxes = 0;
		OutPageChildren = 0;
		TArray<FString> Requests;
		TArray<TSharedRef<SWidget>> Pending = {Menu};
		while (!Pending.IsEmpty())
		{
			const TSharedRef<SWidget> Widget = Pending.Pop();
			FChildren* const Children = Widget->GetChildren();
			if (Widget->GetTypeAsString() == TEXT("SScrollBox"))
			{
				++OutScrollBoxes;
			}
			if (Widget->GetTypeAsString() == TEXT("SVerticalBox"))
			{
				OutPageChildren = FMath::Max(OutPageChildren, Children->Num());
			}
			if (Widget->GetTypeAsString() == TEXT("STextBlock"))
			{
				const FString Text = StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString();
				if (Text.StartsWith(TEXT("Request #")))
				{
					Requests.Add(Text);
				}
			}
			for (int32 Index = 0; Index < Children->Num(); ++Index)
			{
				Pending.Add(Children->GetChildAt(Index));
			}
		}
		return Requests;
	};
	int32 ScrollBoxes = 0;
	int32 PageChildren = 0;
	ReadMenu(DirtyMenu, ScrollBoxes, PageChildren);
	TestEqual(TEXT("Request pages scroll independently of their popup caller"), ScrollBoxes, 1);
	TestEqual(TEXT("Request pages retain 32 requests, an older-page control and a footer"), PageChildren, 34);
	DirtyMenu->SlatePrepass(1.f);
	TestTrue(TEXT("The request popup's desired height is bounded"), DirtyMenu->GetDesiredSize().Y <= 320.f);
	TestEqual(TEXT("Opening the request menu performs no provider-history joins"), View.DirtyJoinBuilds, JoinsBeforeMenu);
	for (const uint64 MeshId : {uint64(302), uint64(303)})
	{
		TSharedRef<FNavigationEventRow> Dirty = MakeShared<FNavigationEventRow>();
		Dirty->Kind = ENavigationRecordKind::Dirty;
		Dirty->ObjectId = RewindDebugger::FObjectId(MeshId);
		Dirty->Event = MakeDoorEvent(MeshId, 0.9);
		Dirty->RecordingTime = 0.9;
		Dirty->ProviderEventIndex = MeshId;
		Model->Events.Add(Dirty);
	}
	const TSharedRef<SWidget> ScopedMenu = UE::Navigation::Rewind::MakeDirtyPathfindingMenu(Model, TEXT("Door"), 0, {}, 1., 0., 7);
	const TArray<FString> SelectedWorldRequests = ReadMenu(ScopedMenu, ScrollBoxes, PageChildren);
	TestTrue(TEXT("All-navmesh menus retain requests from the selected world"), SelectedWorldRequests.ContainsByPredicate([](const FString& Text)
	{
		return Text.StartsWith(TEXT("Request #35 "));
	}));
	TestFalse(TEXT("All-navmesh menus exclude another world's same-named source"), FString::Join(SelectedWorldRequests, TEXT("\n")).Contains(TEXT("Request #302")));
	TestFalse(TEXT("World-scoped menus exclude unresolved mesh worlds"), FString::Join(SelectedWorldRequests, TEXT("\n")).Contains(TEXT("Request #303")));
	const TSharedRef<SWidget> OtherWorldMenu = UE::Navigation::Rewind::MakeDirtyPathfindingMenu(Model, TEXT("Door"), 0, {}, 1., 0., 8);
	TestEqual(TEXT("Another selected world has only its own request"), ReadMenu(OtherWorldMenu, ScrollBoxes, PageChildren).Num(), 1);
	View.ClearSelectedQuery();
	FNavigationPathfindingIssue LargeIssue;
	LargeIssue.Rule = ENavigationPathfindingIssueRule::RepeatedFailure;
	for (uint64 Id = 1000; Id < 5096; ++Id)
	{
		LargeIssue.QueryIds.Add(Id);
	}
	const TSharedRef<SWidget> LargeCard = UE::Navigation::Rewind::MakePathfindingIssueCard(Model, LargeIssue);
	const auto CountActions = [](TSharedRef<SWidget> Root, TSharedPtr<SExpandableArea>& OutArea)
	{
		int32 Count = 0;
		TArray<TSharedRef<SWidget>> Pending = {Root};
		while (!Pending.IsEmpty())
		{
			const TSharedRef<SWidget> Widget = Pending.Pop();
			Count += Widget->GetTypeAsString() == TEXT("SNavigationPathfindingAction") ? 1 : 0;
			if (Widget->GetTypeAsString() == TEXT("SExpandableArea"))
			{
				OutArea = StaticCastSharedRef<SExpandableArea>(Widget);
			}
			FChildren* const Children = Widget->GetChildren();
			for (int32 Index = 0; Index < Children->Num(); ++Index)
			{
				Pending.Add(Children->GetChildAt(Index));
			}
		}
		return Count;
	};
	TSharedPtr<SExpandableArea> RelatedArea;
	TestEqual(TEXT("A collapsed large issue creates no related-query actions"), CountActions(LargeCard, RelatedArea), 0);
	if (TestTrue(TEXT("The related query section is expandable"), RelatedArea.IsValid()))
	{
		RelatedArea->SetExpanded(true);
		TestEqual(TEXT("Expanding a large issue creates one bounded page of query actions"), CountActions(LargeCard, RelatedArea), 32);
	}
	View.SelectQuery(View.MakeKey(42), false);
	Query.Start = FVector::ZeroVector;
	Query.End = FVector(200., 0., 0.);
	Query.Points = {{Query.Start, 100}, {FVector(100., 0., 0.), 101}, {Query.End, 102}};
	Query.Diagnostics.Corridor = {100, 101};
	Query.Diagnostics.CorridorAreas = {4, 5};
	Model->PathfindingQueries.Add(42, MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
	++Model->PathfindingRevision;
	++Model->Revision;
	Overlay->ShowPathfindingTarget({View.MakeKey(42), ENavigationPathfindingTargetKind::Segment, 0, 0},
		SNavigationViewportOverlay::ECardTab::Pathfind);
	const TSharedRef<SVerticalBox> SegmentPanel = Overlay->TabPanels[
		static_cast<int32>(SNavigationViewportOverlay::ECardTab::Pathfind)].ToSharedRef();
	int32 ClosedDisclosures = 0;
	bool bCrossesSummary = false;
	const bool bSegmentTitle = Overlay->Title.ToString() == TEXT("Path segment 1 of 2");
	TArray<TSharedRef<SWidget>> Pending = {SegmentPanel};
	while (!Pending.IsEmpty())
	{
		const TSharedRef<SWidget> Widget = Pending.Pop();
		if (Widget->GetTypeAsString() == TEXT("SExpandableArea"))
		{
			ClosedDisclosures += StaticCastSharedRef<SExpandableArea>(Widget)->IsExpanded() ? 0 : 1;
		}

		if (Widget->GetTypeAsString() == TEXT("SNavigationDisclosure"))
		{
			ClosedDisclosures += StaticCastSharedRef<SNavigationDisclosure>(Widget)->IsExpanded() ? 0 : 1;
		}

		if (Widget->GetTypeAsString() == TEXT("STextBlock"))
		{
			bCrossesSummary |= StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString() == TEXT("Crosses 4 x1, 5 x1");
		}

		FChildren* const Children = Widget->GetChildren();
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			Pending.Add(Children->GetChildAt(Index));
		}
	}

	TestTrue(TEXT("Segment title uses one-based position and total"), bSegmentTitle);
	TestTrue(TEXT("The segment has a concise area summary"), bCrossesSummary);
	TestEqual(TEXT("Polygon rows and engine details start closed"), ClosedDisclosures, 2);
	Overlay->Deactivate();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSimpleLinkCardTest,
	"System.Navigation.Insights.Pathfinding.Widgets.SimpleAndCustomLinkCards",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSimpleLinkCardTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using EKind = ENavigationPathfindingTargetKind;
	using ETab = SNavigationViewportOverlay::ECardTab;
	TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	Model->AddMesh({RewindDebugger::FObjectId(80), 10, TEXT("LinkMesh")});
	FPathfindingIdentity Identity;
	Identity.Id = 8;
	Identity.ObjectId = 80;
	Identity.WorldId = 10;
	Model->PathfindingIdentities.Add(8, Identity);
	FNavigationStateEvent Info;
	Info.Kind = ENavigationRecordKind::Info;
	Info.NavDataId = 80;
	Model->StateModel.Append(Info);
	FNavigationStateEvent Window;
	Window.Kind = ENavigationRecordKind::ViewerWindow;
	Window.NavDataId = 80;
	Window.GetOrAddRarePayload().ViewerId = 1;
	Model->StateModel.Append(Window);
	TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
	Polygons->PolyRefBase = 100;
	Polygons->Areas = {0, 0, 0, 0, 0};
	Polygons->Vertices = {FVector(-100., -100., 0.), FVector(1000., -100., 0.), FVector(-100., 100., 0.)};
	Polygons->TriangleIndices = {0, 1, 2, 0, 1, 2, 0, 1, 2};
	Polygons->TrianglePolygons = {0, 1, 4};
	Polygons->FittedBounds = FBox(FVector(-100., -100., 0.), FVector(1000., 100., 0.));
	FNavigationRecordedLink Simple;
	Simple.Start = FVector(100., 0., 0.);
	Simple.End = FVector(200., 0., 0.);
	Simple.bValidStart = true;
	Simple.bValidEnd = true;
	Simple.OwnerPath = TEXT("/Game/Test.Test:PersistentLevel.NavLinkProxy_Simple");
	Polygons->Links.Add(Simple);
	FNavigationRecordedLink Custom = Simple;
	Custom.Id = 900;
	Custom.Start = FVector(300., 0., 0.);
	Custom.End = FVector(400., 0., 0.);
	Custom.OwnerPath = TEXT("/Game/Test.Test:PersistentLevel.NavLinkProxy_Custom");
	Custom.bBidirectional = true;
	Polygons->Links.Add(Custom);
	FNavigationStateEvent Snapshot;
	Snapshot.Kind = ENavigationRecordKind::Tiles;
	Snapshot.NavDataId = 80;
	Snapshot.SetPolygons(Polygons);
	Snapshot.bPolygonChannel = true;
	Model->StateModel.Append(Snapshot);
	FPathfindingRecord Query;
	Query.Id = 1;
	Query.NavDataId = 8;
	Query.WorldId = 10;
	Query.Start = FVector::ZeroVector;
	Query.End = FVector(500., 0., 0.);
	Query.Points = {{Query.Start, 100}, {Simple.Start, 102, 0, RECAST_STRAIGHTPATH_OFFMESH_CONNECTION},
		{Simple.End, 101}, {Custom.Start, 103, 900, RECAST_STRAIGHTPATH_OFFMESH_CONNECTION},
		{Custom.End, 104}, {Query.End, 104}};
	Query.Diagnostics.Corridor = {100, 102, 101, 103, 104};
	FNavigationStateEvent Event;
	Event.Kind = ENavigationRecordKind::Pathfind;
	Event.SetPathfinding(MakeShared<FPathfindingRecord, ESPMode::ThreadSafe>(Query));
	Model->AppendNavigationEvent(Event);
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	View.SelectQuery(View.MakeKey(1), false);
	const TSharedRef<FNavigationPathfindingDrawData> Data = FNavigationPathfindingDrawData::Build(*Model, View.MakeKey(1), 0.);
	TestEqual(TEXT("Simple and custom off-mesh polygons have captured geometry"), Data->MissingPolygons, 0);
	TestEqual(TEXT("Both captured links remain available"), Data->Links.Num(), 2);
	FNavigationScopedCardExpansion ExpandCards(true);
	const TSharedRef<SNavigationViewportOverlay> Overlay = SNew(SNavigationViewportOverlay).Model(Model);
	for (const int32 Segment : {1, 3})
	{
		Overlay->ShowPathfindingTarget({View.MakeKey(1), EKind::Segment, 0, Segment}, ETab::Link);
		TestTrue(TEXT("Inspecting either off-mesh segment opens the Link card"),
			View.SelectedItem.Kind == EKind::Link && Overlay->bLinkCard && Overlay->LinkTab == ETab::Link);
		TestEqual(TEXT("Simple identity stays zero and custom identity stays registered"), View.SelectedItem.ItemId,
			Segment == 1 ? uint64(0) : uint64(900));
		TestTrue(TEXT("The card retains its exact endpoint instance"), View.SelectedItem.LinkInstance.IsSet());
		const FNavigationPathfindingItemDetails Details = View.ReadItemDetails(View.SelectedItem);
		const FNavigationPathfindingDetailRow* const Direction = Details.Rows.FindByPredicate(
			[](const FNavigationPathfindingDetailRow& Row)
			{
				return Row.Label.ToString() == TEXT("Recorded link direction");
			});
		TestTrue(TEXT("The captured link direction survives inspection"), Direction && Direction->Value.ToString() ==
			(Segment == 1 ? TEXT("One way") : TEXT("Both ways")));
	}

	Overlay->Deactivate();
	return !HasAnyErrors();
}

#endif
