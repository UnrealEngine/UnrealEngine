// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingTrack.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationTypes.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Geometry.h"
#include "Layout/WidgetPath.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "NavigationEventReadModel.h"
#include "SSimpleTimeSlider.h"
#include "SlateGlobals.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SVirtualWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingTrackTest,
	"System.Navigation.Insights.Pathfinding.Tracks.OwnersAndDurations",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingTrackTest::RunTest(const FString& Parameters)
{
	TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	UE::Navigation::FPathfindingIdentity Identity;
	Identity.Id = 8;
	Identity.ObjectId = 900;
	Model->PathfindingIdentities.Add(8, Identity);
	for (const uint64 Id : {uint64(3), uint64(1), uint64(2)})
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = Id;
		Query.OwnerId = Id == 3 ? 8 : 7;
		Query.NavDataId = 8;
		Query.RecordingTime = Id == 2 ? 1.002 : 1.;
		Query.DurationSeconds = 0.01;
		Query.Result = static_cast<uint8>(ENavigationQueryResult::Fail);
		Query.bPartial = true;
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
		Model->AppendNavigationEvent(Event);
	}

	const TSharedRef<FNavigationPathfindingTrack> Track = MakeShared<FNavigationPathfindingTrack>(Model, RewindDebugger::FObjectId(900));
	TestTrue(TEXT("Owner group creates its children"), Track->UpdateOwners(TRange<double>::All()));
	TestFalse(TEXT("Group does not duplicate the Unowned timeline"), Track->GetTimelineView().IsValid());
	TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> Children;
	Track->IterateSubTracks([&Children](TSharedPtr<RewindDebugger::FRewindDebuggerTrack> Child)
	{
		Children.Add(Child);
	});
	TestEqual(TEXT("Only owners with recorded pathfinds have rows"), Children.Num(), 2);
	for (const TSharedPtr<RewindDebugger::FRewindDebuggerTrack>& Child : Children)
	{
		TestEqual(TEXT("All owner rows associate with parent navmesh"), Child->GetUObjectId(), uint64(900));
	}

	Model->GetPathfindingViewModel().FocusOwner(Model->GetSessionGeneration(), uint64(7));
	TestFalse(TEXT("Browser focus never rebuilds owner children"), Track->UpdateOwners(TRange<double>::All()));
	TArray<FNavigationPathfindingTimelineBar> Bars;
	FNavigationPathfindingTrack::BuildBars(*Model, 900, 7, 0., 2., Bars);
	if (!TestEqual(TEXT("Only this recorder owner's pathfinds appear"), Bars.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("Async arrival order does not change time ordering"), Bars[0].Query.QueryId, uint64(1));
	TestEqual(TEXT("Bar ends at exact solve duration"), Bars[0].End, 1.01);
	TestTrue(TEXT("Raw failure and partial remain independent"), Bars[0].bPartial && Bars[0].RawResult == static_cast<uint8>(ENavigationQueryResult::Fail));
	TArray<FNavigationPathfindingQueryKey> Keys;
	FNavigationPathfindingTrack::HitBars(Bars, 0., 2., 200., 100.2, Keys);
	if (!TestEqual(TEXT("Overlapping bars expose every exact pathfind choice"), Keys.Num(), 2))
	{
		return false;
	}
	Model->GetPathfindingViewModel().SelectQuery(Keys.Last(), false);
	TestEqual(TEXT("Choosing an overlap pins its exact ID"), Model->SelectedPathfindingQueryId, uint64(2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingOwnerTrackTest,
	"System.Navigation.Insights.Pathfinding.Tracks.OwnerObjectAdapter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingOwnerTrackTest::RunTest(const FString& Parameters)
{
	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	UE::Navigation::FPathfindingIdentity Owner;
	Owner.Id = 7;
	Owner.ObjectId = 700;
	Owner.AliasObjectId = 701;
	Model->PathfindingIdentities.Add(Owner.Id, Owner);
	for (const uint64 Id : {uint64(8), uint64(9)})
	{
		UE::Navigation::FPathfindingIdentity Mesh;
		Mesh.Id = Id;
		Mesh.ObjectId = Id * 100;
		Model->PathfindingIdentities.Add(Id, Mesh);
		Model->AddMesh({RewindDebugger::FObjectId(Mesh.ObjectId), 1, TEXT("Recorded mesh")});
	}
	const auto AppendQuery = [Model](uint64 Id, uint64 OwnerId, uint64 NavDataId)
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = Id;
		Query.OwnerId = OwnerId;
		Query.NavDataId = NavDataId;
		Query.RecordingTime = 1.;
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
		Model->AppendNavigationEvent(Event);
	};
	AppendQuery(1, 7, 8);
	AppendQuery(2, 7, 9);
	AppendQuery(3, 77, 8);
	AppendQuery(4, 7, 0);
	TestTrue(TEXT("Exact recorded owner object can expose navigation children"), FNavigationPathfindingOwnerTrack::HasQueriesForObject(*Model, 700));
	TestTrue(TEXT("Explicit recorded alias can expose navigation children"), FNavigationPathfindingOwnerTrack::HasQueriesForObject(*Model, 701));
	TestFalse(TEXT("Recorder ID is not a native object ID"), FNavigationPathfindingOwnerTrack::HasQueriesForObject(*Model, 7));
	TestFalse(TEXT("Unrelated native object has no navigation children"), FNavigationPathfindingOwnerTrack::HasQueriesForObject(*Model, 999));
	TestFalse(TEXT("Zero does not create an object root for Unowned"), FNavigationPathfindingOwnerTrack::HasQueriesForObject(*Model, 0));
	TestFalse(TEXT("Navmesh uses its existing navigation root"), FNavigationPathfindingOwnerTrack::HasQueriesForObject(*Model, 800));

	const TSharedRef<FNavigationPathfindingOwnerTrack> Track = MakeShared<FNavigationPathfindingOwnerTrack>(Model, RewindDebugger::FObjectId(700));
	TestTrue(TEXT("Owner discovers both associated meshes"), Track->Update());
	TestEqual(TEXT("Owner root associates with the native owner ID"), Track->GetUObjectId(), uint64(700));
	TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> Meshes;
	Track->IterateSubTracks([&Meshes](TSharedPtr<RewindDebugger::FRewindDebuggerTrack> Child)
	{
		Meshes.Add(Child);
	});
	TestEqual(TEXT("No-data pathfind does not fabricate a mesh"), Meshes.Num(), 2);
	if (Meshes.Num() != 2)
	{
		return false;
	}
	TestEqual(TEXT("First mesh uses native mesh identity"), Meshes[0]->GetUObjectId(), uint64(800));
	TestEqual(TEXT("Second mesh uses native mesh identity"), Meshes[1]->GetUObjectId(), uint64(900));
	TestNotEqual(TEXT("Mesh groups have distinct native tree identities"), Meshes[0]->GetName(), Meshes[1]->GetName());
	int32 OwnerRows = 0;
	StaticCastSharedPtr<FNavigationPathfindingTrack>(Meshes[0])->UpdateOwners(TRange<double>::All());
	Meshes[0]->IterateSubTracks([&OwnerRows](TSharedPtr<RewindDebugger::FRewindDebuggerTrack> Child)
	{
		++OwnerRows;
	});
	TestEqual(TEXT("Owner-origin mesh retains all active owners"), OwnerRows, 2);
	Model->GetPathfindingViewModel().FocusOwner(Model->GetSessionGeneration(), uint64(77));
	TestFalse(TEXT("Browser focus preserves child instances"), Track->Update());
	int32 ChildIndex = 0;
	Track->IterateSubTracks([this, &Meshes, &ChildIndex](TSharedPtr<RewindDebugger::FRewindDebuggerTrack> Child)
	{
		TestTrue(TEXT("Mesh child remains stable"), Meshes.IsValidIndex(ChildIndex) && Child == Meshes[ChildIndex]);
		++ChildIndex;
	});
	AppendQuery(5, 78, 8);
	TestTrue(TEXT("Existing mesh updates new owner membership recursively"), Track->Update());
	Model->Reset();
	TestTrue(TEXT("New session clears stale children"), Track->Update());
	int32 StaleChildren = 0;
	Track->IterateSubTracks([&StaleChildren](TSharedPtr<RewindDebugger::FRewindDebuggerTrack> Child)
	{
		++StaleChildren;
	});
	TestEqual(TEXT("Old root cannot expose the next session's mesh children"), StaleChildren, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingVisibleRangeTest,
	"System.Navigation.Insights.Pathfinding.Tracks.OwnersFollowVisibleRange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingVisibleRangeTest::RunTest(const FString& Parameters)
{
	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	UE::Navigation::FPathfindingIdentity Mesh;
	Mesh.Id = 8;
	Mesh.ObjectId = 900;
	Model->PathfindingIdentities.Add(Mesh.Id, Mesh);
	for (const uint64 OwnerId : {uint64(0), uint64(7), uint64(8)})
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = OwnerId + 1;
		Query.OwnerId = OwnerId;
		Query.NavDataId = Mesh.Id;
		Query.RecordingTime = OwnerId == 0 ? 1. : OwnerId == 7 ? 2. : 4.;
		Query.DurationSeconds = 0.5;
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Query)));
		Model->AppendNavigationEvent(Event);
	}

	FNavigationPathfindingTrack Track(Model, RewindDebugger::FObjectId(900));
	Track.UpdateOwners(TRange<double>::Inclusive(0., 1.));
	TestTrue(TEXT("Only a recorded unowned pathfind creates Unowned"), Track.OwnerIds == TArray<uint64>{0});
	Track.UpdateOwners(TRange<double>(2.25, 3.));
	TestTrue(TEXT("A solve overlapping the range keeps its owner"), Track.OwnerIds == TArray<uint64>{7});
	Track.UpdateOwners(TRange<double>(3., 3.5));
	TestTrue(TEXT("An empty range removes all owner rows including Unowned"), Track.Children.IsEmpty());
	Track.UpdateOwners(TRange<double>(4., 5.));
	TestTrue(TEXT("Moving the range discovers a different owner"), Track.OwnerIds == TArray<uint64>{8});
	Model->Reset();
	Track.UpdateOwners(TRange<double>::All());
	TestTrue(TEXT("Range changes cannot revive a stale generation"), Track.Children.IsEmpty());
	return true;
}

namespace UE::Navigation::Rewind::SliderTests
{
	class SRoutingSlider : public SSimpleTimeSlider
	{
	public:
		void SetContent(TSharedRef<SWidget> Widget)
		{
			ChildSlot[Widget];
		}
	};

	class SInputChild : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SInputChild) {}
		SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_END_ARGS()

		void Construct(const FArguments& Args)
		{
			ChildSlot[Args._Content.Widget];
		}

		virtual FReply OnPreviewMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			++PreviewCount;

			return FReply::Unhandled();
		}

		virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			++MouseDownCount;
			bReceivedEventPath = Event.GetEventPath() != nullptr;

			return bHandleInput ? FReply::Handled() : FReply::Unhandled();
		}

		bool bHandleInput = false;
		bool bReceivedEventPath = false;
		int32 PreviewCount = 0;
		int32 MouseDownCount = 0;
	};
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationPathfindingSliderRoutingTest,
	"System.Navigation.Insights.Pathfinding.Tracks.SliderRouting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNavigationPathfindingSliderRoutingTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	const TCHAR* Cases[] = {TEXT("NestedChild"), TEXT("UnhandledChild"), TEXT("Background"), TEXT("Pan")};
	for (const TCHAR* Case : Cases)
	{
		OutBeautifiedNames.Add(Case);
		OutTestCommands.Add(Case);
	}
}

bool FNavigationPathfindingSliderRoutingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::SliderTests;
	if (!TestTrue(TEXT("Slate is initialized for routing through its real dispatcher"), FSlateApplication::IsInitialized()))
	{
		return false;
	}

	const TSharedRef<SInputChild> Leaf = SNew(SInputChild);
	const TSharedRef<SInputChild> Marked = SNew(SInputChild)[Leaf];
	const bool bNested = Parameters == TEXT("NestedChild");
	Leaf->bHandleInput = bNested;
	Marked->bHandleInput = bNested;
	int32 MarkedPresses = 0;
	if (Parameters != TEXT("Background"))
	{
		const TSharedRef<FSimpleTimeSliderInputMetaData> Metadata = MakeShared<FSimpleTimeSliderInputMetaData>();
		Metadata->OnMouseButtonDown = FSimpleTimeSliderInputMetaData::FOnMouseButtonDown::CreateLambda(
			[&MarkedPresses, bNested](const FGeometry&, const FPointerEvent&)
			{
				++MarkedPresses;
				return bNested ? FReply::Handled() : FReply::Unhandled();
			});
		Marked->AddMetadata(Metadata);
	}

	int32 ScrubCount = 0;
	const TGuardValue<bool> UseArrangedPaths(GSlateFastWidgetPath, false);
	const TSharedRef<SRoutingSlider> Slider = SNew(SRoutingSlider)
		.OnScrubPositionChanged_Lambda([&ScrubCount](double Time, bool bScrubbing)
		{
			++ScrubCount;
		});
	Slider->SetContent(Marked);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(200., 30.));
	Window->SetContent(Slider);
	Window->SlatePrepass(1.f);
	FSlateApplication& Application = FSlateApplication::Get();
	Application.RegisterVirtualWindow(Window);
	ON_SCOPE_EXIT
	{
		Application.UnregisterVirtualWindow(Window);
	};

	const FGeometry Geometry = Window->GetWindowGeometryInScreen();
	FArrangedChildren Arranged(EVisibility::Visible);
	Arranged.AddWidget(FArrangedWidget(Window, Geometry));
	FWidgetPath ArrangedPath(Window, Arranged);
	if (!TestTrue(TEXT("The arranged hierarchy reaches the nested child"), ArrangedPath.ExtendPathTo(FWidgetMatcher(Leaf))))
	{
		return false;
	}

	TArray<FWidgetAndPointer> WidgetsAndPointers;
	for (int32 WidgetIndex = 0; WidgetIndex < ArrangedPath.Widgets.Num(); ++WidgetIndex)
	{
		WidgetsAndPointers.Emplace(ArrangedPath.Widgets[WidgetIndex]);
	}

	const FWidgetPath WidgetPath(MakeArrayView(WidgetsAndPointers));
	const bool bPan = Parameters == TEXT("Pan");
	const FKey Button = bPan ? EKeys::RightMouseButton : EKeys::LeftMouseButton;
	const TSet<FKey> PressedButtons{Button};
	const FPointerEvent Event(0, FVector2f(40.f, 10.f), FVector2f(40.f, 10.f),
		PressedButtons, Button, 0.f, FModifierKeysState());
	const FReply Reply = Application.RoutePointerDownEvent(WidgetPath, Event);
	TestTrue(TEXT("The real Slate dispatcher handles the routed event"), Reply.IsEventHandled());
	if (bNested)
	{
		TestEqual(TEXT("The marked handler receives the press once"), MarkedPresses, 1);
		TestEqual(TEXT("A handled press ends the routing before the nested child"), Leaf->PreviewCount + Leaf->MouseDownCount, 0);
		TestEqual(TEXT("A handled press skips the marked parent's own mouse-down"), Marked->MouseDownCount, 0);
		TestEqual(TEXT("A handled child does not scrub"), ScrubCount, 0);
	}
	else if (Parameters == TEXT("Background"))
	{
		TestEqual(TEXT("Unmarked background scrubs in the preview route"), ScrubCount, 1);
		TestEqual(TEXT("Background preview does not dispatch a child mouse-down"), Leaf->MouseDownCount, 0);
	}
	else
	{
		TestEqual(TEXT("The marked handler receives the press once"), MarkedPresses, 1);
		TestEqual(TEXT("The slider takes a declined press before the children"), Leaf->MouseDownCount + Marked->MouseDownCount, 0);
		TestEqual(TEXT("Only left-button fallback scrubs"), ScrubCount, bPan ? 0 : 1);
		TestTrue(TEXT("Scrub and pan fallback capture the slider"), Reply.GetMouseCaptor() == Slider);
	}

	const FPointerEvent Released(0, FVector2f(40.f, 10.f), FVector2f(40.f, 10.f),
		{}, Button, 0.f, FModifierKeysState());
	Application.RoutePointerUpEvent(WidgetPath, Released);
	TestFalse(TEXT("Releasing the routed pointer clears slider capture"), Slider->HasMouseCapture());

	return !HasAnyErrors();
}

#endif
