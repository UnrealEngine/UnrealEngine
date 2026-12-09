// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNavigationViewportOverlay.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Layout/ArrangedChildren.h"
#include "AI/Navigation/NavigationTypes.h"
#include "InputCoreTypes.h"
#include "Internationalization/Internationalization.h"
#include "Misc/ScopeExit.h"
#include "Misc/AutomationTest.h"
#include "NavigationObjectResolver.h"
#include "NavigationPathfindingPresentation.h"
#include "NavigationPathfindingWidgets.h"
#include "SNavigationPathfindingBrowser.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::Navigation::Rewind::LayoutTests
{
	static bool ContainsText(const TSharedRef<SWidget>& Widget, const FString& Text)
	{
		if (Widget->GetTypeAsString() == TEXT("STextBlock") && StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString() == Text)
		{
			return true;
		}
		FChildren* const Children = Widget->GetChildren();
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			if (ContainsText(Children->GetChildAt(Index), Text))
			{
				return true;
			}
		}
		return false;
	}
	static void Arrange(SWidget& Widget, const FGeometry& Geometry, TMap<SWidget*, FGeometry>& OutGeometry)
	{
		OutGeometry.Add(&Widget, Geometry);
		FArrangedChildren Children(EVisibility::Visible);
		Widget.ArrangeChildren(Geometry, Children);
		for (int32 Index = 0; Index < Children.Num(); ++Index)
		{
			const FArrangedWidget& Child = Children[Index];
			Arrange(*Child.Widget, Child.Geometry, OutGeometry);
		}
	}
	static TSharedPtr<SButton> FindFocusButton(const TSharedRef<SWidget>& Widget)
	{
		if ((Widget->GetTypeAsString() == TEXT("SButton") || Widget->GetTypeAsString() == TEXT("SNavigationPathfindingAction")) && ContainsText(Widget, TEXT("Focus")))
		{
			return StaticCastSharedRef<SButton>(Widget);
		}
		FChildren* const Children = Widget->GetChildren();
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			if (const TSharedPtr<SButton> Button = FindFocusButton(Children->GetChildAt(Index)))
			{
				return Button;
			}
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingLayoutTest,
	"System.Navigation.Insights.Pathfinding.Widgets.Layout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingLayoutTest::RunTest(const FString& Parameters)
{
	for (const TCHAR* Label : {TEXT("Inspect"), TEXT("Focus"), TEXT("Deselect"), TEXT("Open")})
	{
		const TSharedRef<SNavigationPathfindingAction> Action = SNew(SNavigationPathfindingAction).Text(FText::FromString(Label));
		Action->SlatePrepass(1.f);
		const FVector2D DesiredSize(Action->GetDesiredSize());
		AddInfo(FString::Printf(TEXT("PathfindingAction label=%s width=%.2f height=%.2f"),
			Label, DesiredSize.X, DesiredSize.Y));
		TestEqual(TEXT("Every short pathfind action has the shared size"), DesiredSize, FVector2D(64., 24.));
	}
	TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	UE::Navigation::FPathfindingRecord Query;
	Query.Id = 42;
	Query.OwnerId = 7;
	Query.Diagnostics.Corridor = {456, 123, 456};
	Model->PathfindingQueries.Add(42, MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
	Model->GetPathfindingViewModel().SelectQuery(Model->GetPathfindingViewModel().MakeKey(42), false);
	FNavigationScopedCardExpansion ExpandCards(true);
	const TSharedRef<SNavigationViewportOverlay> Overlay = SNew(SNavigationViewportOverlay).Model(Model);
	Overlay->ShowQueryDetails();
	const TSharedRef<SVerticalBox> PathPanel = Overlay->TabPanels[static_cast<int32>(SNavigationViewportOverlay::ECardTab::Path)].ToSharedRef();
	using UE::Navigation::Rewind::LayoutTests::ContainsText;
	TestTrue(TEXT("The Path tab counts each corridor entry"), ContainsText(PathPanel, TEXT("Corridor polygons (3)")));
	TArray<TSharedRef<SWidget>> Pending{PathPanel};
	TArray<FString> PolygonLabels;
	while (!Pending.IsEmpty())
	{
		const TSharedRef<SWidget> Widget = Pending.Pop();
		if (Widget->GetTypeAsString() == TEXT("STextBlock"))
		{
			FString Label = StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString();
			if (Label.StartsWith(TEXT("Polygon ")))
			{
				PolygonLabels.Add(MoveTemp(Label));
			}
		}
		FChildren* const Children = Widget->GetChildren();
		for (int32 Index = Children->Num() - 1; Index >= 0; --Index)
		{
			Pending.Add(Children->GetChildAt(Index));
		}
	}
	TestEqual(TEXT("The Path tab displays every ref in corridor order"),
		FString::Join(PolygonLabels, TEXT(", ")), FString(TEXT("Polygon 456, Polygon 123, Polygon 456")));
	TestTrue(TEXT("Corridor rows offer Select and Focus"), ContainsText(PathPanel, TEXT("Select")) && ContainsText(PathPanel, TEXT("Focus")));
	TestTrue(TEXT("The selection strip is hidden in pathfind details"), Overlay->GetSelectedPathfindStripVisibility() == EVisibility::Collapsed);
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	View.bQueryDetails = false;
	TestTrue(TEXT("The selection strip is shown on a native card"), Overlay->GetSelectedPathfindStripVisibility().IsVisible());
	Overlay->ShowQueryDetails();
	Overlay->bPathfindingGeometryCard = true;
	TestTrue(TEXT("The selection strip is shown on a historical geometry card"), Overlay->GetSelectedPathfindStripVisibility().IsVisible());
	Overlay->DeselectPathfind();
	TestTrue(TEXT("The selection strip hides after deselect"), Overlay->GetSelectedPathfindStripVisibility() == EVisibility::Collapsed);
	View.SelectQuery(View.MakeKey(42), false);
	Overlay->ShowQueryDetails();
	for (const FVector2D Size : {FVector2D(400., 720.), FVector2D(1600., 1000.)})
	{
		for (const float Scale : {1.f, 1.5f})
		{
			const FGeometry Root = FGeometry::MakeRoot(FVector2f(Size), FSlateLayoutTransform(Scale));
			TMap<SWidget*, FGeometry> Geometry;
			FVector2D PreviousCardSize = FVector2D::ZeroVector;
			for (int32 Pass = 0; Pass < 30; ++Pass)
			{
				Overlay->Tick(Root, 0., 0.f);
				// Layout is independent of the live debugger's analysis session.
				Overlay->Inspector->SetVisibility(EVisibility::Visible);
				Overlay->SlatePrepass(Scale);
				Geometry.Reset();
				UE::Navigation::Rewind::LayoutTests::Arrange(*Overlay, Root, Geometry);
				for (const TPair<SWidget*, FGeometry>& Child : Geometry)
				{
					if (Child.Key->GetTypeAsString() == TEXT("SScrollBox"))
					{
						Child.Key->Tick(Child.Value, Pass / 60., 1.f / 60.f);
					}
				}
				const FVector2D CardSize(Overlay->Inspector->GetDesiredSize());
				if (Pass >= 5)
				{
					TestEqual(TEXT("Card size remains stable across thirty scrollbar layout frames"),
						CardSize, PreviousCardSize);
				}

				PreviousCardSize = CardSize;
			}

			const FGeometry* const Inspector = Geometry.Find(Overlay->Inspector.Get());
			if (!TestNotNull(TEXT("Arranged pathfind card exists"), Inspector))
			{
				continue;
			}

			const double CardTop = Root.AbsoluteToLocal(Inspector->GetAbsolutePosition()).Y;
			for (const TPair<SWidget*, FGeometry>& Entry : Geometry)
			{
				if (Entry.Key->GetTypeAsString() == TEXT("SNavigationPathfindingAction"))
				{
					TestEqual(TEXT("Arranged pathfind actions retain their shared height"),
						static_cast<double>(Entry.Value.GetLocalSize().Y), 24.);
				}
			}
			AddInfo(FString::Printf(TEXT("PathfindingUILayout width=%.0f height=%.0f dpi=%.1f card_top=%.2f"),
				Size.X, Size.Y, Scale, CardTop));
		}
	}

	Overlay->Deactivate();
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingItemTabsTest,
	"System.Navigation.Insights.Pathfinding.Widgets.ItemTabs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingItemTabsTest::RunTest(const FString& Parameters)
{
	using ETab = SNavigationViewportOverlay::ECardTab;
	using EKind = ENavigationPathfindingTargetKind;
	TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	UE::Navigation::FPathfindingRecord Query;
	Query.Id = 42;
	Query.Points = {{FVector::ZeroVector}, {FVector(100., 0., 0.)}, {FVector(200., 0., 0.)}};
	Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
	Query.Start = Query.Points[0].Location;
	Query.End = Query.Points.Last().Location;
	Model->PathfindingQueries.Add(Query.Id, MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	View.SelectQuery(View.MakeKey(Query.Id), false);
	FNavigationScopedCardExpansion ExpandCards(true);
	TSharedRef<SNavigationViewportOverlay> Overlay = SNew(SNavigationViewportOverlay).Model(Model);
	Overlay->ShowQueryDetails();
	const auto Visible = [Overlay](ETab Tab)
	{
		return Overlay->bTabVisible[static_cast<int32>(Tab)];
	};
	TestTrue(TEXT("Whole pathfind has Pathfind, Endpoints and Path"), Visible(ETab::Pathfind) && Visible(ETab::Endpoints) && Visible(ETab::Path));
	TestEqual(TEXT("Whole pathfind inputs use the Request tab"),
		Overlay->TabLabels[static_cast<int32>(ETab::Pathfind)].ToString(), FString(TEXT("Request")));
	TestFalse(TEXT("Absent history, issues and dirty evidence have no tabs"), Visible(ETab::Repath) || Visible(ETab::Issues) || Visible(ETab::Dirty));
	for (const ETab Tab : {ETab::Endpoints, ETab::Path, ETab::Repath})
	{
		Overlay->bTabVisible[static_cast<int32>(Tab)] = true;
		Overlay->PolygonTab = Tab;
		TArray<FString> Diagnostics;
		Overlay->CollectDiagnostics(true, Diagnostics);
		const TCHAR* const Expected = Tab == ETab::Endpoints ? TEXT("tab=endpoints") :
			Tab == ETab::Path ? TEXT("tab=path") : TEXT("tab=repath");
		TestTrue(TEXT("Every pathfind tab has a diagnostic name"),
			FString::Join(Diagnostics, TEXT("\n")).Contains(Expected));
	}

	View.InspectItem({View.SelectedQuery, EKind::Segment, 0, 0});
	Overlay->UpdatePathfindInspector();
	TestEqual(TEXT("Segment primary tab is named Segment"), Overlay->TabLabels[static_cast<int32>(ETab::Pathfind)].ToString(), FString(TEXT("Segment")));
	TestTrue(TEXT("Segment has its connections"), Visible(ETab::Connections));
	TestFalse(TEXT("Segment hides whole-pathfind tabs"), Visible(ETab::Endpoints) || Visible(ETab::Path) || Visible(ETab::Repath));
	TArray<TSharedRef<SWidget>> Pending;
	Pending.Add(Overlay->Inspector.ToSharedRef());
	TSharedPtr<SButton> WholePath;
	while (!Pending.IsEmpty())
	{
		const TSharedRef<SWidget> Widget = Pending.Pop();
		FChildren* const Children = Widget->GetChildren();
		if ((Widget->GetTypeAsString() == TEXT("SButton") || Widget->GetTypeAsString() == TEXT("SNavigationPathfindingAction")) && Children->Num() == 1)
		{
			const TSharedRef<SWidget> Content = Children->GetChildAt(0);
			if (Content->GetTypeAsString() == TEXT("STextBlock")
				&& StaticCastSharedRef<STextBlock>(Content)->GetText().ToString() == TEXT("Pathfind #42"))
			{
				WholePath = StaticCastSharedRef<SButton>(Widget);
			}
		}
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			Pending.Add(Children->GetChildAt(Index));
		}
	}
	if (TestTrue(TEXT("Segment exposes the Open pathfind action"), WholePath.IsValid()))
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(200.f, 24.f), FSlateLayoutTransform());
		const FKeyEvent Key(EKeys::SpaceBar, FModifierKeysState(), 0, false, 0, 0);
		WholePath->OnKeyDown(Geometry, Key);
		WholePath->OnKeyUp(Geometry, Key);
		TestTrue(TEXT("Open pathfind selects the whole pathfind"), View.SelectedItem.Kind == EKind::Query);
		TestTrue(TEXT("Open pathfind keeps the pinned pathfind"), View.SelectedQuery == View.MakeKey(Query.Id));
	}
	View.InspectItem({View.SelectedQuery, EKind::RequestedEnd});
	Overlay->UpdatePathfindInspector();
	TestEqual(TEXT("Endpoint primary tab is named Endpoint"), Overlay->TabLabels[static_cast<int32>(ETab::Pathfind)].ToString(), FString(TEXT("Endpoint")));
	TestFalse(TEXT("Endpoint hides pathfind history and path statistics"), Visible(ETab::Repath) || Visible(ETab::Path) || Visible(ETab::Endpoints));
	Query.Id = 43;
	Query.Points.Reset();
	Model->PathfindingQueries.Add(Query.Id, MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
	View.SelectQuery(View.MakeKey(Query.Id), false);
	View.InspectItem({View.SelectedQuery, EKind::RequestedEnd});
	Overlay->UpdatePathfindInspector();
	TestFalse(TEXT("Empty endpoint connections tab is hidden"), Visible(ETab::Connections));
	Query.Id = 44;
	Query.RecordingTime = 10.;
	Query.bEndNotNavigable = true;
	Query.Diagnostics.Stage = ENavigationPathfindingStage::EndProjection;
	Model->PathfindingQueries.Add(Query.Id, MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
	++Model->Revision;
	++Model->PathfindingRevision;
	View.Refresh();
	View.SelectQuery(View.MakeKey(Query.Id), false);
	Overlay->UpdatePathfindInspector(TOptional<double>(9.));
	TestFalse(TEXT("Future pathfind issues do not create a tab"), Visible(ETab::Issues));
	Overlay->UpdatePathfindInspector(TOptional<double>(10.));
	TestTrue(TEXT("Crossing issue time refreshes and reveals its tab"), Visible(ETab::Issues));
	Overlay->UpdatePathfindInspector(TOptional<double>(9.));
	TestFalse(TEXT("Scrubbing back hides the empty Issues tab"), Visible(ETab::Issues));
	View.bQueryDetails = false;
	Overlay->IssueCount = 0;
	Overlay->TabPanels[static_cast<int32>(ETab::Issues)]->ClearChildren();
	Overlay->FillPathfindTab(10.);
	TestEqual(TEXT("Native item cards keep pathfind issues in pathfind details"), Overlay->IssueCount, 0);
	for (uint64 Id = 50; Id < 53; ++Id)
	{
		UE::Navigation::FPathfindingRecord Rejected;
		Rejected.Id = Id;
		Rejected.OwnerId = 77;
		Rejected.Kind = UE::Navigation::EPathfindingRecordKind::RejectedAttempt;
		Rejected.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
		Rejected.RecordingTime = 20. + static_cast<double>(Id - 50) * 0.1;
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Rejected.RecordingTime;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Rejected));
		Model->AppendNavigationEvent(Event);
	}
	View.Refresh();
	View.SelectQuery(View.MakeKey(52), false);
	Overlay->UpdatePathfindInspector(TOptional<double>(21.));
	TestTrue(TEXT("Rejected attempts expose their repeated-failure issues"), Overlay->IssueCount > 0 && Visible(ETab::Issues));
	Overlay->Deactivate();
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingCursorMessageTest,
	"System.Navigation.Insights.UI.FutureRecordMessageTracksCursorAndUsesDisplayTolerance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingCursorMessageTest::RunTest(const FString& Parameters)
{
	TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	UE::Navigation::FPathfindingRecord Query;
	Query.Id = 42;
	Query.RecordingTime = 10.;
	Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
	Model->PathfindingQueries.Add(Query.Id, MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	View.SelectQuery(View.MakeKey(Query.Id), false);
	FNavigationScopedCardExpansion ExpandCards(true);
	TSharedRef<SNavigationViewportOverlay> Overlay = SNew(SNavigationViewportOverlay).Model(Model);
	Overlay->ShowQueryDetails();
	Overlay->UpdatePathfindInspector(TOptional<double>(9.));
	TestEqual(TEXT("The future-record message uses the selected Request panel"),
		Overlay->GetSelectedTab(), SNavigationViewportOverlay::ECardTab::Pathfind);
	const TSharedRef<SWidget> RequestPanel = Overlay->TabPanels[
		static_cast<int32>(SNavigationViewportOverlay::ECardTab::Pathfind)].ToSharedRef();
	TestEqual(TEXT("The card status names the future-record state once"),
		Overlay->NavmeshChip.ToString(), FString(TEXT("Recorded after cursor")));
	TestFalse(TEXT("The future-record body contains no repeated status sentence"),
		UE::Navigation::Rewind::LayoutTests::ContainsText(RequestPanel, TEXT("Recorded after the cursor.")));
	TestTrue(TEXT("A future record reports the current cursor time"),
		UE::Navigation::Rewind::LayoutTests::ContainsText(RequestPanel,
			TEXT("Recorded at 10 s; cursor is 9 s.")));
	Overlay->UpdatePathfindInspector(TOptional<double>(8.));
	TestTrue(TEXT("Scrubbing within the future-record state refreshes its visible cursor time"),
		UE::Navigation::Rewind::LayoutTests::ContainsText(RequestPanel,
			TEXT("Recorded at 10 s; cursor is 8 s.")));
	TestFalse(TEXT("The future-record card removes its previous cursor time"),
		UE::Navigation::Rewind::LayoutTests::ContainsText(RequestPanel,
			TEXT("Recorded at 10 s; cursor is 9 s.")));
	Overlay->UpdatePathfindInspector(TOptional<double>(10. - 5.e-5));
	TestTrue(TEXT("A record within renderer display tolerance shows its normal result without a duplicate chip"),
		Overlay->NavmeshChip.IsEmpty() && View.GetResultText(Query).ToString() == TEXT("Complete")
		&& !UE::Navigation::Rewind::LayoutTests::ContainsText(RequestPanel,
			TEXT("Recorded at 10 s; cursor is")));
	Overlay->UpdatePathfindInspector(TOptional<double>(10.));
	TestTrue(TEXT("Reaching the record preserves its normal result without a duplicate chip"),
		Overlay->NavmeshChip.IsEmpty() && View.GetResultText(Query).ToString() == TEXT("Complete")
		&& !UE::Navigation::Rewind::LayoutTests::ContainsText(RequestPanel,
			TEXT("Recorded at 10 s; cursor is")));
	Overlay->UpdatePathfindInspector(TOptional<double>(8.));
	TestTrue(TEXT("Returning before the record restores the matching cursor message"),
		UE::Navigation::Rewind::LayoutTests::ContainsText(RequestPanel,
			TEXT("Recorded at 10 s; cursor is 8 s.")));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingBrowserRangeTest,
	"System.Navigation.Insights.Pathfinding.Widgets.BrowserRange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingBrowserRangeTest::RunTest(const FString& Parameters)
{
	TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	for (uint64 Id = 1; Id <= 3; ++Id)
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = Id;
		Query.OwnerId = Id == 2 ? 8 : 7;
		Query.RecordingTime = static_cast<double>(Id);
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
		Model->AppendNavigationEvent(Event);
	}
	Model->GetPathfindingViewModel().Refresh();
	TSharedRef<SNavigationPathfindingBrowser> Browser = SNew(SNavigationPathfindingBrowser).Model(Model);
	TestTrue(TEXT("Recorded pathfinds starts expanded"), Browser->Section->IsExpanded());
	Browser->RangeBegin = 1.5;
	Browser->RangeEnd = 3.;
	Browser->RefreshRows();
	TestEqual(TEXT("Header counts only pathfinds in the visible range"), Browser->InRangeQueries, 2);
	TestTrue(TEXT("The visible header renders the in-range count"), UE::Navigation::Rewind::LayoutTests::ContainsText(Browser,
		FText::Format(NSLOCTEXT("NavigationPathfindingBrowser", "RecordedPathfinds", "Recorded pathfinds ({0} in range)"), 2).ToString()));
	TestEqual(TEXT("Rows use the same visible range"), Browser->Rows.Num(), 2);
	const TSharedRef<SWidget> AllRow = Browser->GenerateOwnerWidget(Browser->Owners[0]);
	TestTrue(TEXT("The All entry counts in-range pathfinds across owners"),
		UE::Navigation::Rewind::LayoutTests::ContainsText(AllRow,
			FText::Format(NSLOCTEXT("NavigationPathfindingBrowser", "OwnerCount", "{0} ({1})"),
				NSLOCTEXT("NavigationPathfindingBrowser", "AllOwners", "All recorded entities"), 2).ToString()));
	if (!TestEqual(TEXT("The owner list includes All and both recorded owners"), Browser->Owners.Num(), 3))
	{
		return false;
	}
	TestEqual(TEXT("Each visible owner counts only its one in-range query"), Browser->Owners[1]->QueryCount, 1);
	TestEqual(TEXT("The other visible owner has one in-range query"), Browser->Owners[2]->QueryCount, 1);
	TestEqual(TEXT("All focus applies no synthetic owner restriction"), Browser->GetOwnerFocusTarget(MAX_uint64).Time.Get(-1.), 3.);
	const TSharedPtr<SButton> AllFocus = UE::Navigation::Rewind::LayoutTests::FindFocusButton(AllRow);
	if (TestNotNull(TEXT("The All entry exposes its Focus action"), AllFocus.Get()))
	{
		AllFocus->UpdateAllAttributes();
		TestTrue(TEXT("All focus is enabled when the visible range contains pathfinds"), AllFocus->IsEnabled());
	}
	const TSharedRef<SWidget> OwnerRow = Browser->GenerateOwnerWidget(Browser->Owners[1]);
	const TSharedPtr<SButton> OwnerFocus = UE::Navigation::Rewind::LayoutTests::FindFocusButton(OwnerRow);
	Browser->RangeBegin = 0.5;
	Browser->RangeEnd = 1.5;
	Browser->RefreshRows();
	TestEqual(TEXT("The disjoint owner's entry disappears when its query leaves the range"), Browser->Owners.Num(), 2);
	TestEqual(TEXT("The All entry follows the narrowed range"), Browser->Owners[0]->QueryCount, 1);
	TestEqual(TEXT("The remaining owner is the owner of the in-range query"), Browser->Owners[1]->OwnerId, uint64(7));
	TestEqual(TEXT("An existing owner entry resolves focus from the current range"), Browser->GetOwnerFocusTarget(7).Time.Get(-1.), 1.);
	if (TestNotNull(TEXT("The real owner entry exposes its Focus action"), OwnerFocus.Get()))
	{
		OwnerFocus->UpdateAllAttributes();
		TestTrue(TEXT("The retained owner Focus action follows a different populated range"), OwnerFocus->IsEnabled());
	}
	Browser->RangeBegin = 4.;
	Browser->RangeEnd = 5.;
	Browser->RefreshRows();
	TestEqual(TEXT("Empty ranges report zero"), Browser->InRangeQueries, 0);
	TestEqual(TEXT("An empty range retains only the All entry"), Browser->Owners.Num(), 1);
	TestEqual(TEXT("The empty All entry has zero queries"), Browser->Owners[0]->QueryCount, 0);
	TestFalse(TEXT("An empty range has no owner focus target"), Browser->GetOwnerFocusTarget(7).Time.IsSet());
	if (OwnerFocus && AllFocus)
	{
		OwnerFocus->UpdateAllAttributes();
		AllFocus->UpdateAllAttributes();
		TestFalse(TEXT("An existing owner Focus action disables after the range empties"), OwnerFocus->IsEnabled());
		TestFalse(TEXT("An existing All Focus action disables after the range empties"), AllFocus->IsEnabled());
	}
	// More pathfinds at one timestamp than the removed display limit of 1000 rows allowed.
	constexpr int32 BurstCount = 1001;
	for (int32 QueryIndex = 0; QueryIndex < BurstCount; ++QueryIndex)
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = static_cast<uint64>(QueryIndex) + 4;
		Query.OwnerId = 7;
		Query.RecordingTime = 6.;
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
		Model->AppendNavigationEvent(Event);
	}
	Model->GetPathfindingViewModel().Refresh();
	Browser->RangeBegin = 6.;
	Browser->RangeEnd = 6.;
	Browser->RefreshRows();
	TestEqual(TEXT("An equal-time burst lists every query"), Browser->Rows.Num(), BurstCount);
	TestEqual(TEXT("The browser reports every matching equal-time query"), Browser->MatchingQueries, BurstCount);
	if (TestFalse(TEXT("The equal-time list contains records"), Browser->Rows.IsEmpty()))
	{
		TestEqual(TEXT("The oldest query is listed last"), Browser->Rows.Last()->Id, uint64(4));
	}
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	TestTrue(TEXT("The oldest query can be selected externally"), View.SelectQuery(View.MakeKey(4), false));
	Browser->RefreshRows();
	TestEqual(TEXT("External selection keeps every query listed"), Browser->Rows.Num(), BurstCount);
	TestTrue(TEXT("The list includes the externally selected query"),
		!Browser->Rows.IsEmpty() && Browser->Rows.Last()->Id == View.SelectedQuery.QueryId);
	// Prepending live pathfinds keeps a scrolled viewport anchored to the same older rows and updates incrementally.
	// Clear external selection on the view model and read model before constructing a fresh browser so no scroll-into-view request is queued.
	View.ClearSelectedQuery();
	TSharedRef<SNavigationPathfindingBrowser> AnchoredBrowser = SNew(SNavigationPathfindingBrowser).Model(Model);
	AnchoredBrowser->RangeBegin = 6.;
	AnchoredBrowser->RangeEnd = 7.;
	AnchoredBrowser->RefreshRows();
	AnchoredBrowser->QueryList->SetScrollOffset(10.f);
	for (int32 LiveIndex = 0; LiveIndex < 5; ++LiveIndex)
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = static_cast<uint64>(BurstCount + 4 + LiveIndex);
		Query.OwnerId = 7;
		Query.RecordingTime = 6.5;
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
		Model->AppendNavigationEvent(Event);
	}
	View.Refresh();
	AnchoredBrowser->RefreshRows();
	TestEqual(TEXT("Incremental refresh with 5 new queries touches only those 5 rows"),
		AnchoredBrowser->LastRefreshTouchedRows, 5);
	TestEqual(TEXT("Incremental refresh preserves total row count"),
		AnchoredBrowser->Rows.Num(), BurstCount + 5);
	TestEqual(TEXT("Incremental refresh keeps newest query first"),
		AnchoredBrowser->Rows[0]->Id, static_cast<uint64>(BurstCount + 8));
	TestEqual(TEXT("Prepending live pathfinds advances the scroll offset by the prepended row count"),
		AnchoredBrowser->QueryList->GetScrollOffset(), 15.f);
	// A refresh with no new queries and unchanged scope touches zero rows.
	AnchoredBrowser->RefreshRows();
	TestEqual(TEXT("Unchanged refresh touches zero rows"), AnchoredBrowser->LastRefreshTouchedRows, 0);
	TestFalse(TEXT("The browser has no Show more action"), UE::Navigation::Rewind::LayoutTests::ContainsText(AnchoredBrowser,
		NSLOCTEXT("NavigationPathfindingBrowser", "ShowMore", "Show more").ToString()));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingBrowserLargeRangeTest,
	"System.Navigation.Insights.Pathfinding.Widgets.BrowserLargeRange100k",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingBrowserLargeRangeTest::RunTest(const FString& Parameters)
{
	TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	constexpr int32 TotalQueries = 100000;
	for (int32 Index = 0; Index < TotalQueries; ++Index)
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = static_cast<uint64>(Index) + 1;
		Query.OwnerId = static_cast<uint64>((Index % 16) + 1);
		Query.RecordingTime = static_cast<double>(Index) * 0.01;
		Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
		if ((Index % 10) == 0)
		{
			Query.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
		}
		else if ((Index % 5) == 0)
		{
			Query.bPartial = true;
		}
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
		Model->AppendNavigationEvent(Event);
	}
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	View.Refresh();

	const double StartFull = FPlatformTime::Seconds();
	TSharedRef<SNavigationPathfindingBrowser> Browser = SNew(SNavigationPathfindingBrowser).Model(Model);
	Browser->RangeBegin = -DBL_MAX;
	Browser->RangeEnd = DBL_MAX;
	Browser->RefreshRows();
	const double FullRefreshMs = (FPlatformTime::Seconds() - StartFull) * 1000.0;

	TestEqual(TEXT("Full range reports all 100k in-range pathfinds"), Browser->InRangeQueries, TotalQueries);
	TestEqual(TEXT("Full range reports all 100k matching pathfinds"), Browser->MatchingQueries, TotalQueries);
	if (TestEqual(TEXT("Uncapped Rows array lists all 100k matching pathfinds"),
		Browser->Rows.Num(), TotalQueries))
	{
		TestEqual(TEXT("Newest query is first in list"),
			Browser->Rows[0]->Id, static_cast<uint64>(TotalQueries));
		TestEqual(TEXT("Oldest query is last in list"),
			Browser->Rows.Last()->Id, static_cast<uint64>(1));
	}
	TestEqual(TEXT("Result counts tally all 100k queries"),
		Browser->ResultCounts[static_cast<int32>(ENavigationPathfindingResultFilter::All)], TotalQueries);
	TestEqual(TEXT("Failed result count tallies 10k failed queries"),
		Browser->ResultCounts[static_cast<int32>(ENavigationPathfindingResultFilter::Failed)], TotalQueries / 10);

	// Unchanged incremental refresh with 100k existing queries scans zero rows.
	const double StartUnchanged = FPlatformTime::Seconds();
	Browser->RefreshRows();
	const double UnchangedRefreshMs = (FPlatformTime::Seconds() - StartUnchanged) * 1000.0;
	TestEqual(TEXT("Unchanged 100k refresh touches zero rows"), Browser->LastRefreshTouchedRows, 0);

	// Appending 10 live pathfinds on top of 100k scans only the 10 new queries.
	for (int32 LiveIndex = 0; LiveIndex < 10; ++LiveIndex)
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = static_cast<uint64>(TotalQueries) + 1 + static_cast<uint64>(LiveIndex);
		Query.OwnerId = static_cast<uint64>((LiveIndex % 16) + 1);
		Query.RecordingTime = static_cast<double>(TotalQueries + LiveIndex) * 0.01;
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
		Model->AppendNavigationEvent(Event);
	}
	View.Refresh();
	const double StartDelta = FPlatformTime::Seconds();
	Browser->RefreshRows();
	const double DeltaRefreshMs = (FPlatformTime::Seconds() - StartDelta) * 1000.0;
	TestEqual(TEXT("Incremental 100k live append touches only the 10 new rows"),
		Browser->LastRefreshTouchedRows, 10);
	TestEqual(TEXT("Incremental 100k live append preserves total row count"),
		Browser->Rows.Num(), TotalQueries + 10);
	TestEqual(TEXT("Incremental 100k live append puts newest query first"),
		Browser->Rows[0]->Id, static_cast<uint64>(TotalQueries + 10));

	const uint64 FullRowsBytes = static_cast<uint64>(Browser->Rows.GetAllocatedSize());

	// Scope change (narrowing range to 500 queries) uses binary search and stays fast.
	Browser->RangeBegin = 500.0;
	Browser->RangeEnd = 504.995;
	const double StartNarrow = FPlatformTime::Seconds();
	Browser->RefreshRows();
	const double NarrowRefreshMs = (FPlatformTime::Seconds() - StartNarrow) * 1000.0;
	TestEqual(TEXT("Narrowed range returns exact matching slice"), Browser->Rows.Num(), 500);
	const uint64 NarrowRowsBytes = static_cast<uint64>(Browser->Rows.GetAllocatedSize());

	// A live append whose timestamp is below RangeBegin is excluded by the incremental delta scan (BugHawk 969996/970151).
	{
		TSharedRef<FNavigationEventReadModel> RangeModel = MakeShared<FNavigationEventReadModel>();
		UE::Navigation::FPathfindingRecord EarlyQuery;
		EarlyQuery.Id = 1;
		EarlyQuery.OwnerId = 7;
		EarlyQuery.RecordingTime = 1.;
		FNavigationStateEvent EarlyEvent;
		EarlyEvent.Kind = ENavigationRecordKind::Pathfind;
		EarlyEvent.Time = EarlyQuery.RecordingTime;
		EarlyEvent.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(EarlyQuery));
		RangeModel->AppendNavigationEvent(EarlyEvent);
		RangeModel->GetPathfindingViewModel().Refresh();
		TSharedRef<SNavigationPathfindingBrowser> RangeBrowser = SNew(SNavigationPathfindingBrowser).Model(RangeModel);
		RangeBrowser->RangeBegin = 100.;
		RangeBrowser->RangeEnd = 200.;
		RangeBrowser->RefreshRows();
		TestEqual(TEXT("No queries fall inside [100, 200] initially"), RangeBrowser->Rows.Num(), 0);

		UE::Navigation::FPathfindingRecord StillBeforeRange;
		StillBeforeRange.Id = 2;
		StillBeforeRange.OwnerId = 7;
		StillBeforeRange.RecordingTime = 50.;
		FNavigationStateEvent BeforeEvent;
		BeforeEvent.Kind = ENavigationRecordKind::Pathfind;
		BeforeEvent.Time = StillBeforeRange.RecordingTime;
		BeforeEvent.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(StillBeforeRange));
		RangeModel->AppendNavigationEvent(BeforeEvent);
		RangeModel->GetPathfindingViewModel().Refresh();
		RangeBrowser->RefreshRows();
		TestEqual(TEXT("Live append below RangeBegin is not added by incremental delta"), RangeBrowser->Rows.Num(), 0);
		TestEqual(TEXT("InRangeQueries remains zero for append below RangeBegin"), RangeBrowser->InRangeQueries, 0);
	}

	AddInfo(FString::Printf(
		TEXT("BrowserLargeRange100k: FullRefreshMs=%.3f UnchangedRefreshMs=%.3f Delta10RefreshMs=%.3f Narrow500RefreshMs=%.3f FullRowsBytes=%llu NarrowRowsBytes=%llu TotalQueries=%d"),
		FullRefreshMs, UnchangedRefreshMs, DeltaRefreshMs, NarrowRefreshMs, FullRowsBytes, NarrowRowsBytes, TotalQueries));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingPreviewRowTest,
	"System.Navigation.Insights.Pathfinding.Widgets.PreviewRow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingPreviewRowTest::RunTest(const FString& Parameters)
{
	TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	for (uint64 Id : {uint64(1), uint64(2)})
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = Id;
		Model->PathfindingQueries.Add(Id, MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
	}
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	View.SelectQuery(View.MakeKey(1), false);
	const FNavigationPathfindingTarget Target{View.MakeKey(2)};
	const uint64 Revision = View.SelectionRevision;
	TSharedRef<SNavigationPathfindingPreviewRow> Row = SNew(SNavigationPathfindingPreviewRow).Model(Model).Target(Target);
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(200.f, 24.f), FSlateLayoutTransform());
	TestFalse(TEXT("A different selected pathfind leaves this row unselected"), Row->IsQuerySelected());
	Row->OnMouseEnter(Geometry, FPointerEvent());
	TestFalse(TEXT("Hover alone leaves the row unselected"), Row->IsQuerySelected());
	TestTrue(TEXT("Pointer hover previews the pathfind row"), View.HoveredItem == Target);
	Row->OnMouseLeave(FPointerEvent());
	TestEqual(TEXT("Pointer leave clears row preview"), View.HoveredItem.Query.QueryId, uint64(0));
	Row->OnFocusReceived(Geometry, FFocusEvent());
	TestTrue(TEXT("Keyboard focus previews the pathfind row"), View.HoveredItem == Target);
	Row->OnFocusLost(FFocusEvent());
	TestEqual(TEXT("Focus loss clears row preview"), View.HoveredItem.Query.QueryId, uint64(0));
	const FNavigationPathfindingTarget OtherTarget{View.MakeKey(1)};
	TSharedPtr<SNavigationPathfindingPreviewRow> OtherRow =
		SNew(SNavigationPathfindingPreviewRow).Model(Model).Target(OtherTarget);
	Row->OnFocusReceived(Geometry, FFocusEvent());
	OtherRow->OnMouseEnter(Geometry, FPointerEvent());
	TestTrue(TEXT("Hover temporarily replaces the focused row"), View.HoveredItem == OtherTarget);
	OtherRow->OnMouseLeave(FPointerEvent());
	TestTrue(TEXT("Leaving hover restores the still-focused row"), View.HoveredItem == Target);
	OtherRow->OnMouseEnter(Geometry, FPointerEvent());
	OtherRow.Reset();
	TestTrue(TEXT("Destroying the hovered row restores focus preview"), View.HoveredItem == Target);
	Row->OnFocusLost(FFocusEvent());
	TestEqual(TEXT("Releasing focus removes the fallback"), View.HoveredItem.Query.QueryId, uint64(0));
	OtherRow = SNew(SNavigationPathfindingPreviewRow).Model(Model).Target(OtherTarget);
	Row->OnFocusReceived(Geometry, FFocusEvent());
	OtherRow->OnMouseEnter(Geometry, FPointerEvent());
	Row->OnFocusLost(FFocusEvent());
	TestTrue(TEXT("Focus loss preserves another row's hover"), View.HoveredItem == OtherTarget);
	OtherRow->OnMouseLeave(FPointerEvent());
	TestEqual(TEXT("Hover leave cannot restore a row that lost focus"), View.HoveredItem.Query.QueryId, uint64(0));
	TestEqual(TEXT("Pointer and focus preview preserve pin"), View.SelectedQuery.QueryId, uint64(1));
	TestEqual(TEXT("Pointer and focus preview never publish selection"), View.SelectionRevision, Revision);
	Row->SimulateClick();
	TestEqual(TEXT("Stock button activation pins the row's query"), View.SelectedQuery.QueryId, uint64(2));
	TestTrue(TEXT("Button activation publishes selection"), View.SelectionRevision > Revision);
	TestTrue(TEXT("The newly selected row uses the selected appearance"), Row->IsQuerySelected());
	TestFalse(TEXT("The previously selected row loses the selected appearance"), OtherRow->IsQuerySelected());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingDetailRowRegressionTest,
	"System.Navigation.Insights.UI.DetailActionsStayBesideWrappingValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingDetailRowRegressionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	const TSharedRef<SNavigationPathfindingAction> Inspect =
		SNew(SNavigationPathfindingAction).Text(FText::FromString(TEXT("Inspect")));
	const TSharedRef<SNavigationPathfindingAction> Focus =
		SNew(SNavigationPathfindingAction).Text(FText::FromString(TEXT("Focus")));
	const TSharedRef<SWidget> Actions = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)[Inspect]
		+ SHorizontalBox::Slot().AutoWidth()[Focus];
	const TSharedRef<SWidget> Row = MakePathfindingDetailRow(
		FText::FromString(TEXT("Requested destination")),
		GetPathfindingPositionText(FVector(-24375., 625., 1160.)), FText::GetEmpty(), 140.f, Actions);
	Row->SlatePrepass(1.f);
	const FVector2D RowSize(460., Row->GetDesiredSize().Y);
	TMap<SWidget*, FGeometry> Geometry;
	LayoutTests::Arrange(*Row, FGeometry::MakeRoot(FVector2f(RowSize), FSlateLayoutTransform()), Geometry);
	const FGeometry* const InspectGeometry = Geometry.Find(&Inspect.Get());
	const FGeometry* const FocusGeometry = Geometry.Find(&Focus.Get());
	if (TestNotNull(TEXT("The arranged row retains its Inspect action"), InspectGeometry) &&
		TestNotNull(TEXT("The arranged row retains its Focus action"), FocusGeometry))
	{
		const FVector2D InspectSize(InspectGeometry->GetLocalSize());
		const FVector2D FocusSize(FocusGeometry->GetLocalSize());
		TestEqual(TEXT("Inspect keeps the shared action size"), InspectSize, FVector2D(64., 24.));
		TestEqual(TEXT("Focus keeps the shared action size"), FocusSize, FVector2D(64., 24.));
		TestTrue(TEXT("Actions remain horizontally aligned at the row's right edge"),
			FMath::IsNearlyEqual(FocusGeometry->GetAbsolutePosition().X + 64., 460., 0.1));
		TestTrue(TEXT("Wrapping values keep actions vertically centered in the same row"),
			FMath::IsNearlyEqual(InspectGeometry->GetAbsolutePosition().Y + 12., RowSize.Y * 0.5));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingReviewPresentationTest,
	"System.Navigation.Insights.UI.CoordinatesCostsGapAndIssuePresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingReviewPresentationTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	FInternationalization& Internationalization = FInternationalization::Get();
	FInternationalization::FCultureStateSnapshot CultureState;
	Internationalization.BackupCultureState(CultureState);
	ON_SCOPE_EXIT
	{
		Internationalization.RestoreCultureState(CultureState);
	};
	Internationalization.SetCurrentCulture(TEXT("en-US"));
	using EKind = ENavigationPathfindingTargetKind;
	TestEqual(TEXT("Positions use the endpoint coordinate format"),
		GetPathfindingPositionText(FVector(-24375., 625., 1160.)).ToString(),
		FString(TEXT("X -24375.0  Y 625.0  Z 1160.0 cm")));
	TestEqual(TEXT("Costs group thousands and round to two decimals"),
		GetPathfindingCostText(1294.698).ToString(), FString(TEXT("1,294.70")));
	TestEqual(TEXT("Integral costs retain the same two-decimal precision"),
		GetPathfindingCostText(1.).ToString(), FString(TEXT("1.00")));
	TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	UE::Navigation::FPathfindingRecord Query;
	Query.Id = 42;
	Query.OwnerId = 77;
	Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
	Query.bPartial = true;
	Query.End = FVector(10000., 0., 0.);
	Query.Cost = 1294.698;
	Query.Points.Add({FVector::ZeroVector, 101, 0, 0});
	Query.Points.Add({FVector(100., 0., 0.), 102, 0, 0});
	Model->PathfindingQueries.Add(Query.Id,
		MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
	UE::Navigation::FPathfindingIdentity Owner;
	Owner.Id = Query.OwnerId;
	Owner.DisplayName = TEXT("NavProfileHost");
	Model->PathfindingIdentities.Add(Owner.Id, Owner);
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	const FNavigationPathfindingItemDetails Details = View.ReadItemDetails({View.MakeKey(Query.Id)});
	int32 GapCount = 0;
	int32 CostCount = 0;
	for (const FNavigationPathfindingDetailRow& Detail : Details.Rows)
	{
		const FString Label = Detail.Label.ToString();
		TestFalse(TEXT("Partial endpoints contain no duplicate or ambiguous Difference row"),
			Label == TEXT("Difference") || Label == TEXT("Returned end offset"));
		if (Label == TEXT("Distance to requested destination"))
		{
			++GapCount;
			TestTrue(TEXT("The single gap retains its inspection action"),
				Detail.bSelect && Detail.Target.Kind == EKind::DestinationGap);
		}
		if (Label == TEXT("Path cost"))
		{
			++CostCount;
			TestEqual(TEXT("Path cost consumes the shared cost formatter"),
				Detail.Value.ToString(), FString(TEXT("1,294.70")));
		}
	}

	TestEqual(TEXT("Partial endpoints display the destination gap exactly once"), GapCount, 1);
	TestEqual(TEXT("Partial details display the cost exactly once"), CostCount, 1);
	FNavigationPathfindingIssue Issue;
	Issue.Rule = ENavigationPathfindingIssueRule::OutOfNodes;
	Issue.Severity = ENavigationPathfindingIssueSeverity::Warning;
	Issue.QueryIds.Add(Query.Id);
	const TSharedRef<SWidget> Card = MakePathfindingIssueCard(Model, Issue);
	TestTrue(TEXT("Issues display a severity word"), LayoutTests::ContainsText(Card, TEXT("Warning")));
	TestFalse(TEXT("Issues contain no bare owner line"), LayoutTests::ContainsText(Card, TEXT("NavProfileHost")));
	TestFalse(TEXT("Issues contain no log-style severity prefix"),
		LayoutTests::ContainsText(Card, TEXT("[Warning] ") + View.GetIssueTitle(Issue).ToString()));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingBrowserFitTest,
	"System.Navigation.Insights.Pathfinding.Widgets.BrowserFitsNarrowWidth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingBrowserFitTest::RunTest(const FString& Parameters)
{
	TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	UE::Navigation::FPathfindingIdentity Owner;
	Owner.Id = 7;
	Owner.ObjectId = 7;
	Owner.WorldId = 1;
	Owner.Name = TEXT("NPC_Wildlife_Controller_Default17_With_A_Very_Long_Recorded_Name_That_Needs_Many_Pixels");
	Owner.DisplayName = Owner.Name;
	Model->PathfindingIdentities.Add(Owner.Id, Owner);
	for (uint64 Id = 1; Id <= 3; ++Id)
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = Id;
		Query.OwnerId = 7;
		Query.RecordingTime = static_cast<double>(Id);
		Query.Result = static_cast<uint8>(ENavigationQueryResult::Success);
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
		Model->AppendNavigationEvent(Event);
	}

	Model->GetPathfindingViewModel().Refresh();
	for (const float Width : {450.f, 300.f, 240.f})
	{
		const TSharedRef<SNavigationPathfindingBrowser> Browser = SNew(SNavigationPathfindingBrowser).Model(Model);
		Browser->RangeBegin = 0.;
		Browser->RangeEnd = 10.;
		Browser->RefreshRows();
		Browser->OwnerSelector->SetSelectedItem(Browser->Owners.Num() > 1 ? Browser->Owners[1] : Browser->Owners[0]);
		const FGeometry Root = FGeometry::MakeRoot(FVector2f(FVector2D(Width, 600.)), FSlateLayoutTransform(1.f));
		TMap<SWidget*, FGeometry> Geometry;
		for (int32 Pass = 0; Pass < 4; ++Pass)
		{
			Browser->SlatePrepass(1.f);
			Geometry.Reset();
			UE::Navigation::Rewind::LayoutTests::Arrange(*Browser, Root, Geometry);
			const FGeometry* const QueryListGeometry = Geometry.Find(Browser->QueryList.Get());
			if (!TestNotNull(TEXT("The query list has arranged geometry"), QueryListGeometry))
			{
				return false;
			}
			Browser->QueryList->Tick(*QueryListGeometry, Pass / 60., 1.f / 60.f);
		}

		TestTrue(FString::Printf(TEXT("The browser asks for no more than the %.0f px it is given (desired %.1f)"),
			Width, Browser->GetDesiredSize().X), Browser->GetDesiredSize().X <= Width + 0.5);
		int32 ButtonCount = 0;
		bool bOpenFound = false;
		for (const TPair<SWidget*, FGeometry>& Entry : Geometry)
		{
			const FString Type = Entry.Key->GetTypeAsString();
			if (Type != TEXT("SNavigationPathfindingAction") && Type != TEXT("SComboButton"))
			{
				continue;
			}

			++ButtonCount;
			const FVector2D Minimum(Root.AbsoluteToLocal(Entry.Value.GetAbsolutePosition()));
			const FVector2D Maximum(Root.AbsoluteToLocal(Entry.Value.LocalToAbsolute(Entry.Value.GetLocalSize())));
			TestTrue(FString::Printf(TEXT("%s fits the %.0f px browser width (x %.1f to %.1f)"), *Type, Width, Minimum.X, Maximum.X),
				Minimum.X >= -0.5 && Maximum.X <= Width + 0.5);
			bOpenFound |= Type == TEXT("SNavigationPathfindingAction")
				&& UE::Navigation::Rewind::LayoutTests::ContainsText(Entry.Key->AsShared(), TEXT("Open in Rewind"));
		}

		AddInfo(FString::Printf(TEXT("BrowserFit width=%.0f desired=%.1f rows=%d owners=%d buttons=%d"),
			Width, Browser->GetDesiredSize().X, Browser->Rows.Num(), Browser->Owners.Num(), ButtonCount));
		TestTrue(TEXT("The owner row keeps its Open button"), bOpenFound);
		TestTrue(TEXT("The visible pathfind rows keep a Focus button each"), ButtonCount >= 4);
	}

	return !HasAnyErrors();
}

#endif
