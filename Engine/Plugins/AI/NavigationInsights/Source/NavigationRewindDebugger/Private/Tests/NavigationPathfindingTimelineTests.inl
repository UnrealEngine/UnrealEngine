// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/ArrayView.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/ArrangedWidget.h"
#include "Layout/WidgetPath.h"
#include "Misc/AutomationTest.h"
#include "SlateGlobals.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/SVirtualWindow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "NavigationPathfindingTrack"


class SNavigationPathfindingRoutingSlider : public SSimpleTimeSlider
{
public:
	void SetContent(TSharedRef<SWidget> Widget)
	{
		ChildSlot[Widget];
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingTimelineRoutingTest,
	"System.Navigation.Insights.Pathfinding.Tracks.MarkerInputRouting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingTimelineRoutingTest::RunTest(const FString& Parameters)
{
	// Captured paths must arrange this unpainted window instead of reading cached paint geometry.
	const TGuardValue<bool> UseArrangedPaths(GSlateFastWidgetPath, false);
	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	for (const uint64 Id : {uint64(1), uint64(2)})
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = Id;
		Query.RecordingTime = Id == 1 ? 0.2 : 0.5;
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
		Model->AppendNavigationEvent(Event);
	}

	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	const FNavigationPathfindingQueryKey PreviousKey = View.MakeKey(1);
	const FNavigationPathfindingQueryKey MarkerKey = View.MakeKey(2);
	const TSharedRef<SNavigationPathfindingTimeline> Timeline = SNew(SNavigationPathfindingTimeline)
		.Model(Model).Generation(Model->GetSessionGeneration());
	FNavigationPathfindingTrack::BuildBars(*Model, 0, 0, 0., 1., Timeline->Bars);
	TestEqual(TEXT("The timeline contains both pathfind markers"), Timeline->Bars.Num(), 2);
	int32 ScrubCount = 0;
	double ScrubTime = -1.;
	const TSharedRef<SNavigationPathfindingRoutingSlider> Slider = SNew(SNavigationPathfindingRoutingSlider)
		.ViewRange(TRange<double>(0., 1.))
		.ClampRange(TRange<double>(0., 1.))
		.OnScrubPositionChanged_Lambda([&ScrubCount, &ScrubTime](double Time, bool bScrubbing)
		{
			++ScrubCount;
			ScrubTime = Time;
		});
	using FItem = TSharedPtr<int32>;
	const TArray<FItem> Items = {MakeShared<int32>(1)};
	const TSharedRef<SListView<FItem>> Table = SNew(SListView<FItem>)
		.ListItemsSource(&Items)
		.OnGenerateRow_Lambda([Timeline](FItem Item, const TSharedRef<STableViewBase>& Owner)
		{
			return SNew(STableRow<FItem>, Owner).Padding(0.f)[Timeline];
		});
	Slider->SetContent(Table);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(200., 24.));
	Window->SetContent(Slider);
	Window->SlatePrepass(1.f);
	const FGeometry Geometry = Window->GetWindowGeometryInScreen();
	Table->Tick(Geometry, 0., 0.f);
	Window->SlatePrepass(1.f);
	FArrangedChildren Arranged(EVisibility::Visible);
	Arranged.AddWidget(FArrangedWidget(Window, Geometry));
	FWidgetPath ArrangedPath(Window, Arranged);
	if (!TestTrue(TEXT("The routed path reaches the real timeline child"), ArrangedPath.ExtendPathTo(FWidgetMatcher(Timeline))))
	{
		return false;
	}
	TArray<FWidgetAndPointer> WidgetsAndPointers;
	for (int32 Index = 0; Index < ArrangedPath.Widgets.Num(); ++Index)
	{
		WidgetsAndPointers.Emplace(ArrangedPath.Widgets[Index]);
	}
	const FWidgetPath Path(MakeArrayView(WidgetsAndPointers));
	const FGeometry SliderGeometry = Path.FindArrangedWidget(Slider)->Geometry;
	FSlateApplication& Slate = FSlateApplication::Get();
	Slate.RegisterVirtualWindow(Window);
	const auto Click = [&Slate, &Path](double X)
	{
		const FVector2f Position(FVector2D(X, 12.));
		const FPointerEvent Down(0, Position, Position, {EKeys::LeftMouseButton}, EKeys::LeftMouseButton, 0.f, FModifierKeysState());
		const FReply Reply = Slate.RoutePointerDownEvent(Path, Down);
		const FPointerEvent Up(0, Position, Position, {}, EKeys::LeftMouseButton, 0.f, FModifierKeysState());
		Slate.RoutePointerUpEvent(Path, Up);
		return Reply;
	};

	using EKind = ENavigationPathfindingTargetKind;
	for (const EKind Kind : {EKind::Point, EKind::Segment, EKind::Polygon, EKind::Link})
	{
		TestTrue(TEXT("Previous pathfind pins"), View.SelectQuery(PreviousKey, false));
		TestTrue(TEXT("Previous item selects"), View.InspectItem({PreviousKey, Kind, 0, 0}));
		View.bQueryDetails = false;
		TestTrue(TEXT("Slate routes the marker click"), Click(100.).IsEventHandled());
		TestTrue(TEXT("Marker pins its exact pathfind through the slider preview"), View.SelectedQuery == MarkerKey);
		TestEqual(TEXT("Marker resets the selected item to Pathfind"), View.SelectedItem.Kind, EKind::Query);
		TestEqual(TEXT("Marker clears the selected item index"), View.SelectedItem.Index, INDEX_NONE);
		TestTrue(TEXT("Marker opens Pathfind details"), View.bQueryDetails);
		TestEqual(TEXT("Marker bypasses timeline scrubbing"), ScrubCount, 0);
		View.SelectQuery(PreviousKey, false);
		const FVector2f DoubleClickPosition(100.f, 12.f);
		const FPointerEvent DoubleClick(0, DoubleClickPosition, DoubleClickPosition,
			{EKeys::LeftMouseButton}, EKeys::LeftMouseButton, 0.f, FModifierKeysState());
		TestTrue(TEXT("The real timeline handles double-click before its table row"),
			Slate.RoutePointerDoubleClickEvent(Path, DoubleClick).IsEventHandled());
		TestTrue(TEXT("Double-click pins the marker's exact pathfind"), View.SelectedQuery == MarkerKey);
		TestEqual(TEXT("Double-click preserves the scrub count"), ScrubCount, 0);
	}

	TestTrue(TEXT("Slate routes an empty timeline click"), Click(160.).IsEventHandled());
	TestEqual(TEXT("Empty space scrubs on press and release"), ScrubCount, 2);
	TestTrue(TEXT("Empty space scrubs at the clicked time"), FMath::IsNearlyEqual(ScrubTime, 0.8, 0.000001));
	TestTrue(TEXT("Empty space preserves the pinned pathfind"), View.SelectedQuery == MarkerKey);

	const FVector2f DragStart(140.f, 12.f);
	const FVector2f DragMiddle(150.f, 12.f);
	const FVector2f DragEnd(180.f, 12.f);
	Slate.RoutePointerDownEvent(Path, FPointerEvent(0, DragStart, DragStart, {EKeys::LeftMouseButton}, EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
	const double DragPressTime = ScrubTime;
	TestTrue(TEXT("Empty space captures the mouse for scrubbing"), Slider->HasMouseCapture());
	Slate.RoutePointerMoveEvent(Path, FPointerEvent(0, DragMiddle, DragStart, {EKeys::LeftMouseButton}, FKey(), 0.f, FModifierKeysState()), false);
	const FPointerEvent DragMove(0, DragEnd, DragMiddle, {EKeys::LeftMouseButton}, FKey(), 0.f, FModifierKeysState());
	const SSimpleTimeSlider::FScrubRangeToScreen RangeToScreen(Slider->GetTimeRange(), SliderGeometry.GetLocalSize());
	const double ExpectedDragTime = RangeToScreen.LocalXToInput(SliderGeometry.AbsoluteToLocal(DragMove.GetLastScreenSpacePosition()).X);
	Slate.RoutePointerMoveEvent(Path, DragMove, false);
	Slate.RoutePointerUpEvent(Path, FPointerEvent(0, DragEnd, DragEnd, {}, EKeys::LeftMouseButton, 0.f, FModifierKeysState()));
	TestEqual(TEXT("Empty-space dragging scrubs after the press"), ScrubCount, 4);
	TestTrue(FString::Printf(TEXT("Dragging scrubs to the expected time: actual %.9f, expected %.9f"), ScrubTime, ExpectedDragTime),
		FMath::IsNearlyEqual(ScrubTime, ExpectedDragTime, 0.000001));
	TestTrue(TEXT("Dragging right advances time from the initial press"), ScrubTime > DragPressTime);
	TestFalse(TEXT("Releasing the drag releases mouse capture"), Slider->HasMouseCapture());

	Timeline->RemoveMetaData(Timeline->GetMetaData<FSimpleTimeSliderInputMetaData>().ToSharedRef());
	View.SelectQuery(PreviousKey, false);
	View.InspectItem({PreviousKey, EKind::Point, 0, 0});
	Click(100.);
	TestEqual(TEXT("A child without opt-in retains existing slider scrubbing"), ScrubCount, 6);
	TestTrue(TEXT("Without opt-in the slider leaves the previous pathfind selected"), View.SelectedQuery == PreviousKey);
	TestEqual(TEXT("Without opt-in the slider leaves the previous item selected"), View.SelectedItem.Kind, EKind::Point);
	Slate.UnregisterVirtualWindow(Window);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingTimelinePreviewTest,
	"System.Navigation.Insights.Pathfinding.Tracks.HoverPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingTimelinePreviewTest::RunTest(const FString& Parameters)
{
	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	for (uint64 Id : {uint64(1), uint64(2)})
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = Id;
		Query.RecordingTime = Id == 1 ? 0.2 : 0.5;
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
		Model->AppendNavigationEvent(Event);
	}
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	View.SelectQuery(View.MakeKey(1), false);
	const uint64 Revision = View.SelectionRevision;
	const TSharedRef<SNavigationPathfindingTimeline> Timeline = SNew(SNavigationPathfindingTimeline)
		.Model(Model).Generation(Model->GetSessionGeneration());
	FNavigationPathfindingTrack::BuildBars(*Model, 0, 0, 0., 1., Timeline->Bars);
	Timeline->RangeBegin = 0.;
	Timeline->RangeEnd = 1.;
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2f(200.f, 24.f), FSlateLayoutTransform());
	const FVector2f Position(100.f, 12.f);
	Timeline->OnMouseMove(Geometry, FPointerEvent(0, Position, Position, {}, FKey(), 0.f, FModifierKeysState()));
	TestEqual(TEXT("Timeline hover previews its event"), View.HoveredItem.Query.QueryId, uint64(2));
	Timeline->OnMouseLeave(FPointerEvent());
	TestEqual(TEXT("Timeline leave clears preview"), View.HoveredItem.Query.QueryId, uint64(0));
	Timeline->OnFocusReceived(Geometry, FFocusEvent());
	TestTrue(TEXT("Timeline keyboard focus previews an event"), View.HoveredItem.Query.QueryId != 0);
	const FNavigationPathfindingTarget Focused = View.HoveredItem;
	int32 OtherPreviewOwner = 0;
	const FNavigationPathfindingTarget Other{View.MakeKey(1)};
	View.PreviewItem(Other, &OtherPreviewOwner);
	TestTrue(TEXT("Another widget temporarily replaces the focused timeline preview"), View.HoveredItem == Other);
	View.ClearPreview(Other, &OtherPreviewOwner);
	TestTrue(TEXT("Leaving another widget restores the focused timeline preview"), View.HoveredItem == Focused);
	Timeline->OnFocusLost(FFocusEvent());
	TestEqual(TEXT("Timeline focus loss clears preview"), View.HoveredItem.Query.QueryId, uint64(0));
	TestEqual(TEXT("Timeline preview preserves pin"), View.SelectedQuery.QueryId, uint64(1));
	TestEqual(TEXT("Timeline preview never publishes selection"), View.SelectionRevision, Revision);
	Timeline->PreviewBar(1);
	Timeline->Bars.RemoveAt(0);
	Timeline->RemapPreview();
	TestEqual(TEXT("Range changes remap the preview by pathfind identity"), Timeline->PreviewIndex, 0);
	Timeline->OnKeyDown(Geometry, FKeyEvent(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0));
	TestEqual(TEXT("Enter pins the previewed pathfind after an earlier bar disappears"), View.SelectedQuery.QueryId, uint64(2));
	Timeline->Bars.Reset();
	Timeline->RemapPreview();
	TestEqual(TEXT("Removing the previewed pathfind clears its index"), Timeline->PreviewIndex, INDEX_NONE);
	TestEqual(TEXT("Removing the previewed pathfind clears its published preview"), View.HoveredItem.Query.QueryId, uint64(0));
	FNavigationPathfindingTrack::BuildBars(*Model, 0, 0, 0., 1., Timeline->Bars);
	Timeline->PreviewBar(1);
	Timeline->OnMouseLeave(FPointerEvent());
	Timeline->Bars.RemoveAt(0);
	Timeline->RemapPreview();
	TestEqual(TEXT("Remapping an inactive preview does not publish it again"), View.HoveredItem.Query.QueryId, uint64(0));
	Timeline->ClearBars();
	TestEqual(TEXT("Missing or unbounded views invalidate the bar cache"), Timeline->Revision, MAX_uint64);
	return !HasAnyErrors();
}


#undef LOCTEXT_NAMESPACE
