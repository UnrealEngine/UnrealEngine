// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Features/IModularFeatures.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/InputChord.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBox.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxDefs.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "GenericPlatform/GenericApplication.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Layout/Children.h"
#include "Layout/Geometry.h"
#include "Math/Vector2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "Rendering/SlateLayoutTransform.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "Textures/SlateIcon.h"
#include "UObject/NameTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SWidget.h"
#include "Widgets/Text/STextBlock.h"

// TraceInsightsCore
#include "InsightsCore/Common/SimpleRtti.h"
#include "InsightsCore/Filter/ViewModels/FilterConfigurator.h"
#include "InsightsCore/Filter/ViewModels/Filters.h"
#include "InsightsCore/Timing/ViewModels/BaseTimingTrack.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewExtender.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewSession.h"
#include "InsightsCore/Timing/ViewModels/TimeRulerTrack.h"
#include "InsightsCore/Timing/ViewModels/TimingEvent.h"
#include "InsightsCore/Timing/ViewModels/TimingEventsTrack.h"
#include "InsightsCore/Timing/Widgets/BaseTimingViewCommands.h"
#include "InsightsCore/Timing/Widgets/ITimingViewFeature.h"
#include "InsightsCore/Timing/Widgets/SBaseTimingView.h"

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/InsightsSettings.h"
#include "Insights/Tests/TimingProfilerTests.h"
#include "Insights/TimingProfiler/GraphTracks/TimingGraphTrack.h"
#include "Insights/TimingProfiler/TimingProfilerCommands.h"
#include "Insights/TimingProfiler/TimingProfilerManager.h"
#include "Insights/TimingProfiler/Tracks/MarkersTimingTrack.h"
#include "Insights/TimingProfiler/Widgets/GoToFrameTimingViewFeature.h"
#include "Insights/Widgets/STimingView.h"
#include "Insights/Widgets/TimingViewServices.h"

#include <limits>

#if WITH_AUTOMATION_TESTS

// The tests in this file pin what a timing view does, and in which order, when it is constructed, reset, ticked and
// destroyed, the commands it maps and the menus it builds. Each test creates its own views, which are not added to
// any window; an extender a test registers records the calls it receives for that test's view.

namespace UE::Insights::Automation::TimingViewTests
{

static const FName TimingViewTestName(TEXT("TimingViewAutomationTest"));
static const FString TestTrackEntryLabel(TEXT("Timing View Test Track Entry"));
static const FString TestExtenderEntryLabel(TEXT("Timing View Test Extender Entry"));
static constexpr int32 TestExtenderFilterKey = 1000;

////////////////////////////////////////////////////////////////////////////////////////////////////

/** A track with no content. Its context menu opens its own "Misc" section, as FFrameTimingTrack does. */
class FTimingViewTestTrack : public FBaseTimingTrack
{
	INSIGHTS_DECLARE_RTTI(FTimingViewTestTrack, FBaseTimingTrack)

public:
	FTimingViewTestTrack()
		: FBaseTimingTrack(TEXT("Timing View Test Track"))
	{
	}

	virtual void BuildContextMenu(FMenuBuilder& MenuBuilder) override
	{
		MenuBuilder.BeginSection(TEXT("Misc"));
		MenuBuilder.AddMenuEntry(FText::FromString(TestTrackEntryLabel), FText(), FSlateIcon(), FUIAction());
		MenuBuilder.EndSection();
	}
};

INSIGHTS_IMPLEMENT_RTTI(FTimingViewTestTrack)

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * A timing view that gives the tests access to protected members. While LoadedAutoHideEmptyTracksForTest is set, it
 * records every SaveSetting call and forwards none; otherwise it forwards only the saves of a value equal to the stored
 * one and counts the others, so the tests never change the stored settings.
 */
class STimingViewTestView : public TimingProfiler::STimingView
{
public:
	SLATE_BEGIN_ARGS(STimingViewTestView) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, FName InViewName)
	{
		TimingProfiler::STimingView::Construct(TimingProfiler::STimingView::FArguments(), InViewName);
	}

	void ShowContextMenuForTest()
	{
		ShowContextMenu(FPointerEvent());
	}

	TSharedRef<SWidget> MakeViewModeMenuForTest()
	{
		return MakeViewModeMenu();
	}

	void OpenQuickFindForTest()
	{
		QuickFind_Execute();
	}

	void SetHoveredForTest(const TSharedPtr<FBaseTimingTrack>& InTrack, const TSharedPtr<const ITimingEvent>& InEvent)
	{
		HoveredTrack = InTrack;
		HoveredEvent = InEvent;
	}

	/** Sets the selection without a broadcast. */
	void SetSelectedForTest(const TSharedPtr<FBaseTimingTrack>& InTrack, const TSharedPtr<const ITimingEvent>& InEvent)
	{
		SelectedTrack = InTrack;
		SelectedEvent = InEvent;
	}

	/** Gives the view a custom filter, of which the view holds the only reference. */
	TSharedRef<FFilterConfigurator> SetCustomFilterForTest()
	{
		TSharedRef<FFilterConfigurator> Filter = MakeShared<FFilterConfigurator>();
		CustomFilterConfigurator = Filter;
		return Filter;
	}

	TSharedRef<FBaseTimingTrack> GetMarkersTrackForTest() const
	{
		return MarkersTrack;
	}

	bool IsAutoHideEmptyTracksEnabledForTest() const
	{
		return IsAutoHideEmptyTracksEnabled();
	}

	/** The view name when Construct creates the main graph track. */
	FName ViewNameAtCreateMainGraphTrackForTest;

	/** The number of SaveSetting calls whose value differs from the one stored in the Insights settings. Not forwarded. */
	int32 NumSavesThatChangeTheStoredValue = 0;

	/** If set, LoadSettings returns this auto-hide value instead of the stored one. */
	TOptional<bool> LoadedAutoHideEmptyTracksForTest;

	/** The saves while LoadedAutoHideEmptyTracksForTest is set: "AutoHideEmptyTracks:<value>", or "Other" for another setting. */
	TArray<FString> SettingsSavedWhileLoadIsForced;

protected:
	virtual TSharedPtr<FGraphTrack> CreateMainGraphTrack() override
	{
		ViewNameAtCreateMainGraphTrackForTest = GetName();
		return TimingProfiler::STimingView::CreateMainGraphTrack();
	}

	virtual void LoadSettings(FSettings& OutSettings) const override
	{
		TimingProfiler::STimingView::LoadSettings(OutSettings);
		if (LoadedAutoHideEmptyTracksForTest.IsSet())
		{
			OutSettings.bAutoHideEmptyTracks = LoadedAutoHideEmptyTracksForTest.GetValue();
		}
	}

	virtual void SaveSetting(ESetting Setting, const FSettings& Settings) override
	{
		if (LoadedAutoHideEmptyTracksForTest.IsSet())
		{
			if (Setting == ESetting::AutoHideEmptyTracks)
			{
				SettingsSavedWhileLoadIsForced.Add(Settings.bAutoHideEmptyTracks ? TEXT("AutoHideEmptyTracks:true") : TEXT("AutoHideEmptyTracks:false"));
			}
			else
			{
				SettingsSavedWhileLoadIsForced.Add(TEXT("Other"));
			}
			return;
		}

		const FInsightsSettings& Stored = FInsightsManager::Get()->GetSettings();
		bool bChangesStoredValue = false;
		switch (Setting)
		{
		case ESetting::AutoHideEmptyTracks:
			bChangesStoredValue = Settings.bAutoHideEmptyTracks != Stored.IsAutoHideEmptyTracksEnabled();
			break;
		case ESetting::AllowPanningOnScreenEdges:
			bChangesStoredValue = Settings.bAllowPanningOnScreenEdges != Stored.IsPanningOnScreenEdgesEnabled();
			break;
		case ESetting::SmoothZooming:
			bChangesStoredValue = Settings.bSmoothZooming != Stored.IsSmoothZoomingEnabled();
			break;
		case ESetting::AutoScroll:
			bChangesStoredValue = Settings.bAutoScroll != Stored.IsAutoScrollEnabled();
			break;
		case ESetting::AutoScrollFrameAlignment:
			bChangesStoredValue = Settings.AutoScrollFrameAlignment != Stored.GetAutoScrollFrameAlignment();
			break;
		case ESetting::AutoScrollViewportOffsetPercent:
			bChangesStoredValue = Settings.AutoScrollViewportOffsetPercent != Stored.GetAutoScrollViewportOffsetPercent();
			break;
		case ESetting::AutoScrollMinDelay:
			bChangesStoredValue = Settings.AutoScrollMinDelay != Stored.GetAutoScrollMinDelay();
			break;
		}
		if (bChangesStoredValue)
		{
			++NumSavesThatChangeTheStoredValue;
			return;
		}

		TimingProfiler::STimingView::SaveSetting(Setting, Settings);
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * An extender that records the calls it receives for the test view (identified by its name) in an event log.
 * Registered for the lifetime of the object, so the views that exist meanwhile call it too; it ignores them.
 */
class FTimingViewTestExtender : public Timing::ITimingViewExtender
{
public:
	FTimingViewTestExtender()
	{
		IModularFeatures::Get().RegisterModularFeature(Timing::TimingViewExtenderFeatureName, this);
	}

	virtual ~FTimingViewTestExtender()
	{
		IModularFeatures::Get().UnregisterModularFeature(Timing::TimingViewExtenderFeatureName, this);
	}

	/** Events in call order: "BeginSession", "EndSession:WithTracks" or "EndSession:NoTracks". The tests add their own. */
	TArray<FString> Events;

	/** If true, OnBeginSession adds TestTrack as a scrollable track and OnEndSession removes it. */
	bool bAddTrackInBeginSession = false;
	TSharedPtr<FTimingViewTestTrack> TestTrack;
	bool bTestTrackRemovedInEndSession = false;

	/** State seen by the last OnEndSession. */
	int32 NumExtendersAtEndSession = -1;
	bool bQuickFindTabSpawnerRegisteredAtEndSession = false;
	bool bHasSelectedEventAtEndSession = false;
	bool bHasCustomFilterAtEndSession = false;

	/**
	 * The view's selected event and custom filter, if the view holds the only references to them; OnEndSession records
	 * whether they still exist. This needs no access to the view, which may already be partly destroyed.
	 */
	TWeakPtr<const ITimingEvent> ViewSelectedEvent;
	TWeakPtr<FFilterConfigurator> ViewCustomFilter;

	/** State seen by ExtendMenuToolbars. */
	int32 NumExtendMenuToolbarsCalls = 0;
	int32 NumExtendersAtExtendMenuToolbars = -1;
	bool bHasMainGraphTrackAtExtendMenuToolbars = false;
	bool bHasCommandListAtExtendMenuToolbars = false;
	bool bQuickFindTabSpawnerRegisteredAtExtendMenuToolbars = false;

	/** The context menu passed to ExtendGlobalContextMenu, and the label of each of its blocks once its widget is made. */
	TSharedPtr<FMultiBox> ContextMenu;
	TSharedRef<TMap<const FMultiBlock*, FString>> ContextMenuLabels = MakeShared<TMap<const FMultiBlock*, FString>>();

	/** The keys of the Quick Find filters that the list holds when AddQuickFindFilters is called, before this extender adds its own. */
	TArray<FString> QuickFindFilterKeys;
	int32 NumAddQuickFindFiltersCalls = 0;

	static FName GetQuickFindTabId()
	{
		return FName(TEXT("InsightsQuickFind_") + TimingViewTestName.ToString());
	}

	virtual void OnBeginSession(Timing::ITimingViewSession& InSession) override
	{
		if (InSession.GetName() != TimingViewTestName)
		{
			return;
		}
		Events.Add(TEXT("BeginSession"));
		if (bAddTrackInBeginSession)
		{
			TestTrack = MakeShared<FTimingViewTestTrack>();
			InSession.AddScrollableTrack(TestTrack);
		}
	}

	virtual void OnEndSession(Timing::ITimingViewSession& InSession) override
	{
		if (InSession.GetName() != TimingViewTestName)
		{
			return;
		}
		int32 NumTracks = 0;
		InSession.EnumerateTracks([&NumTracks](TSharedPtr<FBaseTimingTrack> Track) { ++NumTracks; });
		Events.Add(NumTracks > 0 ? TEXT("EndSession:WithTracks") : TEXT("EndSession:NoTracks"));

		NumExtendersAtEndSession = IModularFeatures::Get().GetModularFeatureImplementationCount(Timing::TimingViewExtenderFeatureName);
		bQuickFindTabSpawnerRegisteredAtEndSession = FGlobalTabmanager::Get()->HasTabSpawner(GetQuickFindTabId());

		bHasSelectedEventAtEndSession = ViewSelectedEvent.IsValid();
		bHasCustomFilterAtEndSession = ViewCustomFilter.IsValid();

		if (TestTrack.IsValid())
		{
			bTestTrackRemovedInEndSession = InSession.RemoveTrack(TestTrack);
			TestTrack.Reset();
		}
	}

	virtual bool ExtendGlobalContextMenu(Timing::ITimingViewSession& InSession, FMenuBuilder& InMenuBuilder) override
	{
		if (InSession.GetName() != TimingViewTestName)
		{
			return false;
		}

		InMenuBuilder.BeginSection(TEXT("TimingViewTests"));
		InMenuBuilder.AddMenuEntry(FText::FromString(TestExtenderEntryLabel), FText(), FSlateIcon(), FUIAction());
		InMenuBuilder.EndSection();

		ContextMenu = InMenuBuilder.GetMultiBox();
		ContextMenuLabels->Reset();
		ContextMenu->ModifyBlockWidgetAfterMake.BindLambda(
			[Labels = ContextMenuLabels](const TSharedRef<SMultiBoxWidget>& InMultiBoxWidget, const FMultiBlock& InBlock, const TSharedRef<SWidget>& InBlockWidget)
			{
				Labels->Add(&InBlock, FindFirstText(InBlockWidget));
				return InBlockWidget;
			});
		return true;
	}

	virtual void AddQuickFindFilters(TSharedPtr<FFilterConfigurator> FilterConfigurator) override
	{
		++NumAddQuickFindFiltersCalls;
		QuickFindFilterKeys.Reset();
		const TSharedPtr<TArray<TSharedPtr<FFilter>>>& AvailableFilters = FilterConfigurator->GetAvailableFilters();
		if (AvailableFilters.IsValid())
		{
			for (const TSharedPtr<FFilter>& Filter : *AvailableFilters)
			{
				QuickFindFilterKeys.Add(FString::FromInt(Filter->GetKey()));
			}
		}

		FilterConfigurator->Add(MakeShared<FFilter>(
			TestExtenderFilterKey,
			FText::FromString(TEXT("Timing View Test Filter")),
			FText(),
			EFilterDataType::Int64,
			nullptr,
			FFilterService::Get()->GetIntegerOperators()));
	}

	virtual void ExtendMenuToolbars(Timing::ITimingViewSession& InSession, FToolBarBuilder& LeftToolbar, FToolBarBuilder& RightToolbar) override
	{
		if (InSession.GetName() != TimingViewTestName)
		{
			return;
		}
		TimingProfiler::STimingView& View = static_cast<TimingProfiler::STimingView&>(InSession);
		++NumExtendMenuToolbarsCalls;
		NumExtendersAtExtendMenuToolbars = IModularFeatures::Get().GetModularFeatureImplementationCount(Timing::TimingViewExtenderFeatureName);
		bHasMainGraphTrackAtExtendMenuToolbars = View.GetMainTimingGraphTrack().IsValid();
		bHasCommandListAtExtendMenuToolbars = View.GetCommandList().IsValid();
		bQuickFindTabSpawnerRegisteredAtExtendMenuToolbars = FGlobalTabmanager::Get()->HasTabSpawner(GetQuickFindTabId());
	}

	// The view calls an extender in simplified mode only if it allows it; the tests need every call.
	virtual bool IsAllowedInSimplifiedMode() const override
	{
		return true;
	}

private:
	/** Returns the text of the first STextBlock in the widget tree (depth first): the label of a menu entry. */
	static FString FindFirstText(const TSharedRef<SWidget>& InWidget)
	{
		if (InWidget->GetType() == FName(TEXT("STextBlock")))
		{
			return StaticCastSharedRef<STextBlock>(InWidget)->GetText().ToString();
		}
		FChildren* Children = InWidget->GetChildren();
		for (int32 ChildIndex = 0; Children && ChildIndex < Children->Num(); ++ChildIndex)
		{
			FString Text = FindFirstText(Children->GetChildAt(ChildIndex));
			if (!Text.IsEmpty())
			{
				return Text;
			}
		}
		return FString();
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/** Creates the test view and starts its session, as the hosts do. */
static TSharedRef<STimingViewTestView> CreateTestView()
{
	TSharedRef<STimingViewTestView> View = SNew(STimingViewTestView, TimingViewTestName);
	View->Reset(true);
	return View;
}

/** Releases the test's reference to its view and checks that nothing else keeps the view alive. */
static void DestroyTestView(FAutomationTestBase& Test, TSharedPtr<STimingViewTestView>& View)
{
	const TWeakPtr<STimingViewTestView> WeakView = View;
	View.Reset();
	Test.TestFalse(TEXT("The view is destroyed"), WeakView.IsValid());
}

/** The format of the view's Scroll Log View entry label, from the view's localization key. */
static FText GetScrollLogViewLabelFormat()
{
	return NSLOCTEXT("UE::Insights::TimingProfiler::STimingView", "ContextMenu_ScrollLogView_Fmt", "Scroll Log View (\u2192 {0})");
}

/**
 * Describes a block of a menu: "Cmd:<command name>" for a command entry, "Entry:<label>" for another entry. The
 * Scroll Log View label ends with the time at the mouse position, so it is described by its format.
 */
static TArray<FString> DescribeMenuEntries(const FMultiBox& InMenu, const TMap<const FMultiBlock*, FString>& InLabels)
{
	const FString ScrollLogViewLabelFormat = GetScrollLogViewLabelFormat().ToString();
	const FString ScrollLogViewLabelStart = ScrollLogViewLabelFormat.Left(ScrollLogViewLabelFormat.Find(TEXT("{0}")));

	TArray<FString> Entries;
	for (const TSharedRef<const FMultiBlock>& Block : InMenu.GetBlocks())
	{
		if (Block->GetType() != EMultiBlockType::MenuEntry)
		{
			continue;
		}
		if (const TSharedPtr<const FUICommandInfo> Action = Block->GetAction())
		{
			Entries.Add(TEXT("Cmd:") + Action->GetCommandName().ToString());
		}
		else
		{
			FString Label = InLabels.FindRef(&Block.Get());
			if (!ScrollLogViewLabelStart.IsEmpty() && Label.StartsWith(ScrollLogViewLabelStart))
			{
				Label = ScrollLogViewLabelFormat;
			}
			Entries.Add(TEXT("Entry:") + Label);
		}
	}
	return Entries;
}

/** Checks that Actual starts with Expected and reports both lists if it does not. */
static void TestStartsWith(FAutomationTestBase& Test, const TCHAR* What, const TArray<FString>& Actual, const TArray<FString>& Expected)
{
	bool bStartsWith = Actual.Num() >= Expected.Num();
	for (int32 Index = 0; bStartsWith && Index < Expected.Num(); ++Index)
	{
		bStartsWith = Actual[Index] == Expected[Index];
	}
	if (!bStartsWith)
	{
		Test.AddError(FString::Printf(TEXT("%s: expected the list to start with [%s], got [%s]"), What, *FString::Join(Expected, TEXT(", ")), *FString::Join(Actual, TEXT(", "))));
	}
}

static void TestEqualLists(FAutomationTestBase& Test, const TCHAR* What, const TArray<FString>& Actual, const TArray<FString>& Expected)
{
	if (Actual != Expected)
	{
		Test.AddError(FString::Printf(TEXT("%s: expected [%s], got [%s]"), What, *FString::Join(Expected, TEXT(", ")), *FString::Join(Actual, TEXT(", "))));
	}
}

} // namespace UE::Insights::Automation::TimingViewTests

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Insights::Automation
{

// The view's five shared states are registered as extenders when it is created, before Construct runs an extender
// loop. Construct sets the view name before it creates the main graph track, and both happen before the extenders'
// ExtendMenuToolbars; BindCommands (which creates the command list) and the Quick Find tab spawner come after that loop.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimingViewConstructOrderTest, TestNames::GetTimingInsightsName() + TEXT("TimingView.ConstructOrder"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTimingViewConstructOrderTest::RunTest(const FString& Parameters)
{
	using namespace TimingViewTests;

	TGuardValue<bool> DownSamplingGuard(FTimingEventsTrack::bUseDownSampling, FTimingEventsTrack::bUseDownSampling);
	FTimingViewTestExtender Extender;
	const int32 NumExtendersBefore = IModularFeatures::Get().GetModularFeatureImplementationCount(Timing::TimingViewExtenderFeatureName);
	TSharedPtr<STimingViewTestView> View = CreateTestView();

	TestEqual(TEXT("The view name is set when Construct creates the main graph track"), View->ViewNameAtCreateMainGraphTrackForTest, TimingViewTestName);
	TestEqual(TEXT("ExtendMenuToolbars is called once for the view, and sees the view name"), Extender.NumExtendMenuToolbarsCalls, 1);
	TestEqual(TEXT("The five shared states are registered when the extenders extend the toolbars"), Extender.NumExtendersAtExtendMenuToolbars, NumExtendersBefore + 5);
	TestTrue(TEXT("The main graph track exists when the extenders extend the toolbars"), Extender.bHasMainGraphTrackAtExtendMenuToolbars);
	TestFalse(TEXT("The command list is created after the extenders extend the toolbars"), Extender.bHasCommandListAtExtendMenuToolbars);
	TestFalse(TEXT("The Quick Find tab spawner is registered after the extenders extend the toolbars"), Extender.bQuickFindTabSpawnerRegisteredAtExtendMenuToolbars);

	TestTrue(TEXT("Construct creates the command list"), View->GetCommandList().IsValid());
	TestTrue(TEXT("Construct registers the Quick Find tab spawner"), FGlobalTabmanager::Get()->HasTabSpawner(FTimingViewTestExtender::GetQuickFindTabId()));

	DestroyTestView(*this, View);
	return !HasAnyErrors();
}

// Reset adds the time ruler, markers and main graph tracks, in this order, then broadcasts the time selection, hover
// and selection changes, then calls the extenders' OnBeginSession; a later Reset calls OnEndSession first, while the
// tracks still exist. The default tracks keep their order values. Reset saves no changed setting value, and it saves
// the auto-hide setting when the loaded value differs from the reset viewport's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimingViewResetOrderTest, TestNames::GetTimingInsightsName() + TEXT("TimingView.ResetOrder"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTimingViewResetOrderTest::RunTest(const FString& Parameters)
{
	using namespace TimingViewTests;

	TGuardValue<bool> DownSamplingGuard(FTimingEventsTrack::bUseDownSampling, FTimingEventsTrack::bUseDownSampling);
	FTimingViewTestExtender Extender;
	TSharedPtr<STimingViewTestView> View = SNew(STimingViewTestView, TimingViewTestName);

	const TSharedRef<FBaseTimingTrack> TimeRulerTrack = View->GetTimeRulerTrack();
	const TSharedRef<FBaseTimingTrack> MarkersTrack = View->GetMarkersTrackForTest();
	const TSharedPtr<FBaseTimingTrack> GraphTrack = View->GetMainTimingGraphTrack();
	if (!TestTrue(TEXT("The view has a main graph track"), GraphTrack.IsValid()))
	{
		return false;
	}

	const FDelegateHandle TrackAddedHandle = View->OnTrackAdded().AddLambda([&Extender, &TimeRulerTrack, &MarkersTrack, &GraphTrack](const TSharedPtr<const FBaseTimingTrack> Track)
	{
		if (Track.Get() == &TimeRulerTrack.Get())
		{
			Extender.Events.Add(TEXT("TrackAdded:TimeRuler"));
		}
		else if (Track.Get() == &MarkersTrack.Get())
		{
			Extender.Events.Add(TEXT("TrackAdded:Markers"));
		}
		else if (Track.Get() == GraphTrack.Get())
		{
			Extender.Events.Add(TEXT("TrackAdded:MainGraph"));
		}
	});
	const FDelegateHandle SelectionChangedHandle = View->OnSelectionChanged().AddLambda([&Extender](Timing::ETimeChangedFlags InFlags, double InStartTime, double InEndTime)
	{
		Extender.Events.Add(TEXT("SelectionChanged"));
	});
	const FDelegateHandle HoveredTrackChangedHandle = View->OnHoveredTrackChanged().AddLambda([&Extender](const TSharedPtr<FBaseTimingTrack> InTrack)
	{
		Extender.Events.Add(TEXT("HoveredTrackChanged"));
	});
	const FDelegateHandle HoveredEventChangedHandle = View->OnHoveredEventChanged().AddLambda([&Extender](const TSharedPtr<const ITimingEvent> InEvent)
	{
		Extender.Events.Add(TEXT("HoveredEventChanged"));
	});
	const FDelegateHandle SelectedTrackChangedHandle = View->OnSelectedTrackChanged().AddLambda([&Extender](const TSharedPtr<FBaseTimingTrack> InTrack)
	{
		Extender.Events.Add(TEXT("SelectedTrackChanged"));
	});
	const FDelegateHandle SelectedEventChangedHandle = View->OnSelectedEventChanged().AddLambda([&Extender](const TSharedPtr<const ITimingEvent> InEvent)
	{
		Extender.Events.Add(TEXT("SelectedEventChanged"));
	});

	View->Reset(true);

	TestEqualLists(*this, TEXT("Reset(true)"), Extender.Events,
		{ TEXT("TrackAdded:TimeRuler"), TEXT("TrackAdded:Markers"), TEXT("TrackAdded:MainGraph"), TEXT("SelectionChanged"), TEXT("BeginSession") });

	// Extenders can add top docked tracks of their own in OnBeginSession; the list stays sorted by order value.
	const TArray<TSharedPtr<FBaseTimingTrack>>& TopDockedTracks = View->GetTrackList(ETimingTrackLocation::TopDocked);
	TArray<FString> DefaultTopDockedTracks;
	for (int32 Index = 0; Index < TopDockedTracks.Num(); ++Index)
	{
		const FBaseTimingTrack* Track = TopDockedTracks[Index].Get();
		if (Track == &TimeRulerTrack.Get())
		{
			DefaultTopDockedTracks.Add(TEXT("TimeRuler"));
		}
		else if (Track == &MarkersTrack.Get())
		{
			DefaultTopDockedTracks.Add(TEXT("Markers"));
		}
		else if (Track == GraphTrack.Get())
		{
			DefaultTopDockedTracks.Add(TEXT("MainGraph"));
		}
		if (Index > 0)
		{
			TestTrue(FString::Printf(TEXT("Top docked track %d is sorted by order"), Index), TopDockedTracks[Index - 1]->GetOrder() <= Track->GetOrder());
		}
	}
	TestEqualLists(*this, TEXT("The default top docked tracks"), DefaultTopDockedTracks, { TEXT("TimeRuler"), TEXT("Markers"), TEXT("MainGraph") });
	TestEqual(TEXT("Time ruler order"), TimeRulerTrack->GetOrder(), FTimingTrackOrder::TimeRuler);
	TestEqual(TEXT("Markers track order"), MarkersTrack->GetOrder(), FTimingTrackOrder::Markers);
	TestEqual(TEXT("Main graph track order"), GraphTrack->GetOrder(), FTimingTrackOrder::First);
	TestFalse(TEXT("The main graph track starts hidden"), GraphTrack->IsVisible());
	TestEqual(TEXT("Main graph track height"), GraphTrack->GetHeight(), 200.0f);
	TestTrue(TEXT("The time marker is reset to +infinity"), View->GetTimeMarker() == std::numeric_limits<double>::infinity());

	// A hovered and a selected track and event make Reset broadcast their reset.
	const TSharedRef<FTimingViewTestTrack> TestTrack = MakeShared<FTimingViewTestTrack>();
	View->SetHoveredForTest(TestTrack, MakeShared<FTimingEvent>(TestTrack, 1.0, 2.0, 0));
	View->SetSelectedForTest(TestTrack, MakeShared<FTimingEvent>(TestTrack, 3.0, 4.0, 0));
	Extender.Events.Reset();

	View->Reset();

	TestEqualLists(*this, TEXT("Reset(false)"), Extender.Events,
		{ TEXT("EndSession:WithTracks"), TEXT("TrackAdded:TimeRuler"), TEXT("TrackAdded:Markers"), TEXT("TrackAdded:MainGraph"),
		  TEXT("SelectionChanged"), TEXT("HoveredTrackChanged"), TEXT("HoveredEventChanged"), TEXT("SelectedTrackChanged"), TEXT("SelectedEventChanged"),
		  TEXT("BeginSession") });

	// With the stored settings, Reset calls SaveSetting only if the stored auto-hide value differs from the reset
	// viewport's, so this check may see no call.
	TestEqual(TEXT("Reset saves no changed setting value"), View->NumSavesThatChangeTheStoredValue, 0);

	// Each Reset resets the viewport to auto-hide on, so only the Reset that loads auto-hide off saves it, through
	// SaveSetting.
	for (const bool bLoadedAutoHideEmptyTracks : { false, true })
	{
		View->LoadedAutoHideEmptyTracksForTest = bLoadedAutoHideEmptyTracks;
		View->Reset();
		TestEqual(FString::Printf(TEXT("Reset applies the loaded auto-hide value %s"), bLoadedAutoHideEmptyTracks ? TEXT("true") : TEXT("false")),
			View->IsAutoHideEmptyTracksEnabledForTest(), bLoadedAutoHideEmptyTracks);
	}
	View->LoadedAutoHideEmptyTracksForTest.Reset();
	TestEqualLists(*this, TEXT("Settings saved by the two Resets with a loaded auto-hide value of false, then true"), View->SettingsSavedWhileLoadIsForced, { TEXT("AutoHideEmptyTracks:false") });

	View->OnTrackAdded().Remove(TrackAddedHandle);
	View->OnSelectionChanged().Remove(SelectionChangedHandle);
	View->OnHoveredTrackChanged().Remove(HoveredTrackChangedHandle);
	View->OnHoveredEventChanged().Remove(HoveredEventChangedHandle);
	View->OnSelectedTrackChanged().Remove(SelectedTrackChangedHandle);
	View->OnSelectedEventChanged().Remove(SelectedEventChangedHandle);
	DestroyTestView(*this, View);
	return !HasAnyErrors();
}

// Destroying a view clears its tracks, its selected event and its custom filter before the extenders' OnEndSession
// (so a RemoveTrack there broadcasts nothing), calls OnEndSession once, and only then unregisters the five shared
// states and the Quick Find tab spawner.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimingViewDestroyOrderTest, TestNames::GetTimingInsightsName() + TEXT("TimingView.DestroyOrder"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTimingViewDestroyOrderTest::RunTest(const FString& Parameters)
{
	using namespace TimingViewTests;

	TGuardValue<bool> DownSamplingGuard(FTimingEventsTrack::bUseDownSampling, FTimingEventsTrack::bUseDownSampling);
	FTimingViewTestExtender Extender;
	Extender.bAddTrackInBeginSession = true;

	TSharedPtr<STimingViewTestView> View = CreateTestView();
	TestTrue(TEXT("The extender's track is added in OnBeginSession"), Extender.TestTrack.IsValid() && View->GetAllTracks().Contains(Extender.TestTrack->GetId()));

	// Shared, so the lambda never refers to a destroyed local, even if the view outlives the test.
	const TSharedRef<int32> NumTrackRemovedBroadcasts = MakeShared<int32>(0);
	View->OnTrackRemoved().AddLambda([NumTrackRemovedBroadcasts](const TSharedPtr<const FBaseTimingTrack> Track)
	{
		++(*NumTrackRemovedBroadcasts);
	});

	{
		const TSharedRef<FTimingViewTestTrack> SelectedTrack = MakeShared<FTimingViewTestTrack>();
		const TSharedRef<const ITimingEvent> SelectedEvent = MakeShared<FTimingEvent>(SelectedTrack, 1.0, 2.0, 0);
		View->SetSelectedForTest(SelectedTrack, SelectedEvent);
		Extender.ViewSelectedEvent = SelectedEvent;
	}
	Extender.ViewCustomFilter = View->SetCustomFilterForTest();

	const int32 NumExtendersBefore = IModularFeatures::Get().GetModularFeatureImplementationCount(Timing::TimingViewExtenderFeatureName);
	Extender.Events.Reset();

	// The view now holds the only references to its selected event and custom filter.
	TestTrue(TEXT("The view holds its selected event and custom filter"), Extender.ViewSelectedEvent.IsValid() && Extender.ViewCustomFilter.IsValid());
	DestroyTestView(*this, View);

	TestEqualLists(*this, TEXT("Extender calls while the view is destroyed"), Extender.Events, { TEXT("EndSession:NoTracks") });
	TestFalse(TEXT("The selected event is cleared before OnEndSession"), Extender.bHasSelectedEventAtEndSession);
	TestFalse(TEXT("The custom filter is cleared before OnEndSession"), Extender.bHasCustomFilterAtEndSession);
	TestFalse(TEXT("RemoveTrack in OnEndSession finds nothing to remove"), Extender.bTestTrackRemovedInEndSession);
	TestEqual(TEXT("No OnTrackRemoved broadcast while the view is destroyed"), *NumTrackRemovedBroadcasts, 0);
	TestEqual(TEXT("The shared states are still registered during OnEndSession"), Extender.NumExtendersAtEndSession, NumExtendersBefore);
	TestTrue(TEXT("The Quick Find tab spawner is still registered during OnEndSession"), Extender.bQuickFindTabSpawnerRegisteredAtEndSession);
	TestEqual(TEXT("The five shared states are unregistered"), IModularFeatures::Get().GetModularFeatureImplementationCount(Timing::TimingViewExtenderFeatureName), NumExtendersBefore - 5);
	TestFalse(TEXT("The Quick Find tab spawner is unregistered"), FGlobalTabmanager::Get()->HasTabSpawner(FTimingViewTestExtender::GetQuickFindTabId()));

	return !HasAnyErrors();
}

// Every command of the two timing view command contexts is mapped in the view's command list with its default chord,
// the shared states map theirs into the same list, the BaseTimingViewCommands context is the parent of the
// TimingViewCommands context, and no two commands mapped in the list share a default chord.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimingViewCommandsTest, TestNames::GetTimingInsightsName() + TEXT("TimingView.Commands"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTimingViewCommandsTest::RunTest(const FString& Parameters)
{
	using namespace TimingViewTests;

	TGuardValue<bool> DownSamplingGuard(FTimingEventsTrack::bUseDownSampling, FTimingEventsTrack::bUseDownSampling);
	TSharedPtr<STimingViewTestView> View = CreateTestView();
	const TSharedPtr<FUICommandList> CommandList = View->GetCommandList();
	if (!TestTrue(TEXT("The view has a command list"), CommandList.IsValid()))
	{
		return false;
	}

	FInputBindingManager& InputBindingManager = FInputBindingManager::Get();

	const TSharedPtr<FBindingContext> TimingViewContext = InputBindingManager.GetContextByName(TEXT("TimingViewCommands"));
	if (TestTrue(TEXT("The TimingViewCommands context is registered"), TimingViewContext.IsValid()))
	{
		TestTrue(TEXT("The parent of the TimingViewCommands context is BaseTimingViewCommands"), TimingViewContext->GetContextParent() == FName(TEXT("BaseTimingViewCommands")));
	}

	TArray<TSharedPtr<FUICommandInfo>> BaseCommands;
	InputBindingManager.GetCommandInfosFromContext(TEXT("BaseTimingViewCommands"), BaseCommands);
	TestEqual(TEXT("Number of BaseTimingViewCommands"), BaseCommands.Num(), 7);

	TArray<TSharedPtr<FUICommandInfo>> MappedCommands;
	for (const TCHAR* Context : { TEXT("BaseTimingViewCommands"), TEXT("TimingViewCommands") })
	{
		TArray<TSharedPtr<FUICommandInfo>> Commands;
		InputBindingManager.GetCommandInfosFromContext(Context, Commands);
		for (const TSharedPtr<FUICommandInfo>& Command : Commands)
		{
			TestTrue(FString::Printf(TEXT("%s.%s is mapped"), Context, *Command->GetCommandName().ToString()), CommandList->IsActionMapped(Command));
		}
		MappedCommands.Append(Commands);
	}

	for (const TCHAR* SharedStateContext : { TEXT("FrameTimingViewCommands"), TEXT("ThreadTimingViewCommands"), TEXT("LoadingTimingViewCommands"), TEXT("FileActivityTimingViewCommands"), TEXT("FTimingRegionsViewCommands") })
	{
		TArray<TSharedPtr<FUICommandInfo>> Commands;
		InputBindingManager.GetCommandInfosFromContext(SharedStateContext, Commands);
		const int32 NumMappedBefore = MappedCommands.Num();
		for (const TSharedPtr<FUICommandInfo>& Command : Commands)
		{
			if (CommandList->IsActionMapped(Command))
			{
				MappedCommands.Add(Command);
			}
		}
		TestTrue(FString::Printf(TEXT("A command of %s is mapped in the view's command list"), SharedStateContext), MappedCommands.Num() > NumMappedBefore);
	}

	struct FExpectedChord
	{
		TSharedPtr<FUICommandInfo> Command;
		FInputChord Chord;
	};
	const FBaseTimingViewCommands& Base = FBaseTimingViewCommands::Get();
	const TimingProfiler::FTimingViewCommands& Derived = TimingProfiler::FTimingViewCommands::Get();
	const FExpectedChord ExpectedChords[] =
	{
		{ Base.AutoHideEmptyTracks, FInputChord(EKeys::V) },
		{ Base.PanningOnScreenEdges, FInputChord() },
		{ Base.ToggleSmoothZooming, FInputChord() },
		{ Base.ToggleCompactMode, FInputChord(EKeys::C) },
		{ Base.ShowMainGraphTrack, FInputChord(EKeys::G) },
		{ Base.QuickFind, FInputChord(EModifierKey::Control, EKeys::F) },
		{ Base.GoToTime, FInputChord(EModifierKey::Control, EKeys::T) },
		{ Derived.GoToFrame, FInputChord(EModifierKey::Control, EKeys::G) },
		{ Derived.TrimAndSaveAs, FInputChord() },
		{ Derived.NextAnnotation, FInputChord(EModifierKey::Control, EKeys::N) },
		{ Derived.PrevAnnotation, FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::N) },
		{ Derived.ToggleFloatingAnnotations, FInputChord() },
		{ Derived.ToggleAllAnnotationVisibility, FInputChord() },
		{ Derived.AddPointAnnotation, FInputChord(EModifierKey::Control, EKeys::B) },
		{ Derived.AddRangeAnnotation, FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::B) },
		{ Derived.AddEventAnnotation, FInputChord(EModifierKey::Control | EModifierKey::Alt, EKeys::B) },
		{ Derived.FindPreviousInstance, FInputChord(EModifierKey::Shift, EKeys::Comma) },
		{ Derived.FindNextInstance, FInputChord(EModifierKey::Shift, EKeys::Period) },
		{ Derived.FindMaxInstance, FInputChord(EModifierKey::Shift, EKeys::Slash) },
		{ Derived.FindPreviousInstanceInSelection, FInputChord(EKeys::Comma) },
		{ Derived.FindNextInstanceInSelection, FInputChord(EKeys::Period) },
		{ Derived.FindMaxInstanceInSelection, FInputChord(EKeys::Slash) },
	};
	for (const FExpectedChord& Expected : ExpectedChords)
	{
		if (TestTrue(TEXT("The command is registered"), Expected.Command.IsValid()))
		{
			TestTrue(FString::Printf(TEXT("%s default chord is %s"), *Expected.Command->GetCommandName().ToString(), *Expected.Chord.GetInputText().ToString()),
				Expected.Command->GetDefaultChord(EMultipleKeyBindingIndex::Primary) == Expected.Chord);
		}
	}

	TMap<FString, FString> CommandByChord;
	for (const TSharedPtr<FUICommandInfo>& Command : MappedCommands)
	{
		for (const EMultipleKeyBindingIndex ChordIndex : { EMultipleKeyBindingIndex::Primary, EMultipleKeyBindingIndex::Secondary })
		{
			const FInputChord& Chord = Command->GetDefaultChord(ChordIndex);
			if (!Chord.IsValidChord())
			{
				continue;
			}
			const FString ChordText = Chord.GetInputText().ToString();
			const FString CommandName = Command->GetBindingContext().ToString() + TEXT(".") + Command->GetCommandName().ToString();
			if (const FString* Other = CommandByChord.Find(ChordText))
			{
				AddError(FString::Printf(TEXT("%s and %s share the default chord %s"), **Other, *CommandName, *ChordText));
			}
			else
			{
				CommandByChord.Add(ChordText, CommandName);
			}
		}
	}

	DestroyTestView(*this, View);
	return !HasAnyErrors();
}

// The view's context menu lists the hovered track's entries, then Quick Find, Go To Frame, Go To Time, Scroll Log
// View, the two hovered event entries, Trim and Save As, then the extenders' entries; each view entry appears once,
// also when the hovered track opens its own "Misc" section.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimingViewContextMenuOrderTest, TestNames::GetTimingInsightsName() + TEXT("TimingView.ContextMenuOrder"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTimingViewContextMenuOrderTest::RunTest(const FString& Parameters)
{
	using namespace TimingViewTests;

	// The view is not in a window, so the menu is built but cannot be shown.
	AddExpectedMessage(TEXT("Menu could not be pushed"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2, false);

	TGuardValue<bool> DownSamplingGuard(FTimingEventsTrack::bUseDownSampling, FTimingEventsTrack::bUseDownSampling);
	FTimingViewTestExtender Extender;
	TSharedPtr<STimingViewTestView> View = CreateTestView();

	// The labels of the view's entries without a command, from the view's localization keys.
	const FString ScrollableEntry = TEXT("Entry:") + NSLOCTEXT("UE::Insights::TimingProfiler::STimingView", "TrackLocationMenu_MoveToScrollable", "Scrollable").ToString();
	const FString ScrollLogViewEntry = TEXT("Entry:") + GetScrollLogViewLabelFormat().ToString();
	const FString SelectEventTimeRangeEntry = TEXT("Entry:") + NSLOCTEXT("UE::Insights::TimingProfiler::STimingView", "ContextMenu_SelectEventTimeRange", "Select Time Range of Event").ToString();
	const FString CopyEventEntry = TEXT("Entry:") + NSLOCTEXT("UE::Insights::TimingProfiler::STimingView", "ContextMenu_Copy", "Copy Event To Clipboard").ToString();

	const FString ExtenderEntry = TEXT("Entry:") + TestExtenderEntryLabel;
	const TArray<FString> ViewEntries =
	{
		TEXT("Cmd:QuickFind"),
		TEXT("Cmd:GoToFrame"),
		TEXT("Cmd:GoToTime"),
		ScrollLogViewEntry,
		SelectEventTimeRangeEntry,
		CopyEventEntry,
		TEXT("Cmd:TrimAndSaveAs"),
	};

	auto CheckMenu = [this, &Extender, &ExtenderEntry, &ViewEntries](const TCHAR* What, const TArray<FString>& ExpectedStart)
	{
		if (!TestTrue(FString::Printf(TEXT("%s: the extenders get the context menu"), What), Extender.ContextMenu.IsValid()))
		{
			return;
		}
		const TArray<FString> Entries = DescribeMenuEntries(*Extender.ContextMenu, *Extender.ContextMenuLabels);
		AddInfo(FString::Printf(TEXT("%s: [%s]"), What, *FString::Join(Entries, TEXT(", "))));

		TArray<FString> ExpectedWithExtender = ExpectedStart;
		ExpectedWithExtender.Add(ExtenderEntry);
		TestStartsWith(*this, What, Entries, ExpectedWithExtender);

		for (const FString& ViewEntry : ViewEntries)
		{
			const int32 ExpectedCount = ExpectedStart.Contains(ViewEntry) ? 1 : 0;
			const int32 Count = Entries.FilterByPredicate([&ViewEntry](const FString& Entry) { return Entry == ViewEntry; }).Num();
			TestEqual(FString::Printf(TEXT("%s: number of %s entries"), What, *ViewEntry), Count, ExpectedCount);
		}
		Extender.ContextMenu.Reset();
	};

	View->ShowContextMenuForTest();
	CheckMenu(TEXT("No hovered track"),
		{ TEXT("Cmd:QuickFind"), TEXT("Cmd:GoToFrame"), TEXT("Cmd:GoToTime"), ScrollLogViewEntry, TEXT("Cmd:TrimAndSaveAs") });

	const TSharedRef<FTimingViewTestTrack> HoveredTrack = MakeShared<FTimingViewTestTrack>();
	View->SetHoveredForTest(HoveredTrack, MakeShared<FTimingEvent>(HoveredTrack, 1.0, 2.0, 0));
	View->ShowContextMenuForTest();
	View->SetHoveredForTest(nullptr, nullptr);
	CheckMenu(TEXT("Hovered track and event"),
		{ ScrollableEntry, TEXT("Entry:") + TestTrackEntryLabel, TEXT("Cmd:QuickFind"), TEXT("Cmd:GoToFrame"), TEXT("Cmd:GoToTime"), ScrollLogViewEntry,
		  SelectEventTimeRangeEntry, CopyEventEntry, TEXT("Cmd:TrimAndSaveAs") });

	DestroyTestView(*this, View);
	return !HasAnyErrors();
}

// The View Mode menu has the View Mode section, then the depth limit and coloring mode sections, then the Misc
// Settings section.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimingViewViewModeMenuOrderTest, TestNames::GetTimingInsightsName() + TEXT("TimingView.ViewModeMenuOrder"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTimingViewViewModeMenuOrderTest::RunTest(const FString& Parameters)
{
	using namespace TimingViewTests;

	TGuardValue<bool> DownSamplingGuard(FTimingEventsTrack::bUseDownSampling, FTimingEventsTrack::bUseDownSampling);
	TSharedPtr<STimingViewTestView> View = CreateTestView();

	const TSharedRef<SWidget> MenuWidget = View->MakeViewModeMenuForTest();
	if (!TestTrue(TEXT("The View Mode menu is a multibox widget"), MenuWidget->GetType() == FName(TEXT("SMultiBoxWidget"))))
	{
		return false;
	}

	// The section headings and the menu entries, in menu order; an entry without a command is "Entry".
	TArray<FString> Entries;
	for (const TSharedRef<const FMultiBlock>& Block : StaticCastSharedRef<SMultiBoxWidget>(MenuWidget)->GetMultiBox()->GetBlocks())
	{
		if (Block->GetType() == EMultiBlockType::Heading)
		{
			Entries.Add(TEXT("Heading:") + Block->GetExtensionHook().ToString());
		}
		else if (Block->GetType() == EMultiBlockType::MenuEntry)
		{
			const TSharedPtr<const FUICommandInfo> Action = Block->GetAction();
			Entries.Add(Action.IsValid() ? TEXT("Cmd:") + Action->GetCommandName().ToString() : FString(TEXT("Entry")));
		}
	}
	TestEqualLists(*this, TEXT("View Mode menu"), Entries,
		{
			TEXT("Heading:ViewMode"), TEXT("Cmd:ToggleCompactMode"), TEXT("Cmd:AutoHideEmptyTracks"),
			TEXT("Heading:TrackDepthLimits"), TEXT("Entry"),
			TEXT("Heading:CpuThreadTrackColoringMode"), TEXT("Entry"), TEXT("Entry"), TEXT("Entry"), TEXT("Entry"), TEXT("Entry"), TEXT("Entry"),
			TEXT("Heading:Misc"), TEXT("Cmd:PanningOnScreenEdges"), TEXT("Cmd:ToggleSmoothZooming"),
		});

	DestroyTestView(*this, View);
	return !HasAnyErrors();
}

// When the extenders add their Quick Find filters, the list already has the start time, end time, duration and track
// filters, then the timer, metadata and region filters. Opening Quick Find spawns its tab in a floating window; the test closes it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimingViewQuickFindFilterOrderTest, TestNames::GetTimingInsightsName() + TEXT("TimingView.QuickFindFilterOrder"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTimingViewQuickFindFilterOrderTest::RunTest(const FString& Parameters)
{
	using namespace TimingViewTests;

	TGuardValue<bool> DownSamplingGuard(FTimingEventsTrack::bUseDownSampling, FTimingEventsTrack::bUseDownSampling);
	FTimingViewTestExtender Extender;
	TSharedPtr<STimingViewTestView> View = CreateTestView();

	View->OpenQuickFindForTest();
	TestTrue(TEXT("Quick Find opens its tab"), FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FTimingViewTestExtender::GetQuickFindTabId())).IsValid());
	View->CloseQuickFindTab();
	TestFalse(TEXT("Quick Find closes its tab"), FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FTimingViewTestExtender::GetQuickFindTabId())).IsValid());

	TestEqual(TEXT("The extenders add their Quick Find filters once"), Extender.NumAddQuickFindFiltersCalls, 1);

	// Extenders called before the test extender, in the order the modular features list them, may have added filters
	// after the view's.
	TArray<FString> Expected;
	for (const EFilterField Field : { EFilterField::StartTime, EFilterField::EndTime, EFilterField::Duration, EFilterField::TrackName,
		EFilterField::TimerId, EFilterField::TimerName, EFilterField::Metadata, EFilterField::RegionName, EFilterField::RegionCategory })
	{
		Expected.Add(FString::FromInt(static_cast<int32>(Field)));
	}
	TestStartsWith(*this, TEXT("Quick Find filter keys when the extenders add their filters"), Extender.QuickFindFilterKeys, Expected);

	DestroyTestView(*this, View);
	return !HasAnyErrors();
}

// Two live views with the same name get different Quick Find tab ids: the second id has the suffix "_1". Destroying
// the first view keeps the second view's tab spawner, and Quick Find of the second view opens the second view's tab.
// A view named None always gets the suffix.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimingViewQuickFindTabIdTest, TestNames::GetTimingInsightsName() + TEXT("TimingView.QuickFindTabId"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTimingViewQuickFindTabIdTest::RunTest(const FString& Parameters)
{
	using namespace TimingViewTests;

	TGuardValue<bool> DownSamplingGuard(FTimingEventsTrack::bUseDownSampling, FTimingEventsTrack::bUseDownSampling);
	const FName FirstTabId = FTimingViewTestExtender::GetQuickFindTabId();
	const FName SecondTabId(FirstTabId.ToString() + TEXT("_1"));
	const FName UnnamedTabId(TEXT("InsightsQuickFind_None_1"));

	TSharedPtr<STimingViewTestView> FirstView = CreateTestView();
	TSharedPtr<STimingViewTestView> SecondView = CreateTestView();
	TestTrue(TEXT("The first view registers the plain tab id"), FGlobalTabmanager::Get()->HasTabSpawner(FirstTabId));
	TestTrue(TEXT("The second view registers the tab id with a suffix"), FGlobalTabmanager::Get()->HasTabSpawner(SecondTabId));

	DestroyTestView(*this, FirstView);
	TestFalse(TEXT("Destroying the first view unregisters its tab id"), FGlobalTabmanager::Get()->HasTabSpawner(FirstTabId));
	TestTrue(TEXT("Destroying the first view keeps the second view's tab spawner"), FGlobalTabmanager::Get()->HasTabSpawner(SecondTabId));

	SecondView->OpenQuickFindForTest();
	TestTrue(TEXT("Quick Find of the second view opens its tab"), FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(SecondTabId)).IsValid());
	SecondView->CloseQuickFindTab();
	TestFalse(TEXT("Quick Find of the second view closes its tab"), FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(SecondTabId)).IsValid());

	DestroyTestView(*this, SecondView);
	TestFalse(TEXT("Destroying the second view unregisters its tab id"), FGlobalTabmanager::Get()->HasTabSpawner(SecondTabId));

	TSharedPtr<STimingViewTestView> UnnamedView = SNew(STimingViewTestView, NAME_None);
	UnnamedView->Reset(true);
	TestTrue(TEXT("A view named None registers the tab id with a suffix"), FGlobalTabmanager::Get()->HasTabSpawner(UnnamedTabId));
	TestFalse(TEXT("A view named None does not register the plain tab id"), FGlobalTabmanager::Get()->HasTabSpawner(FName(TEXT("InsightsQuickFind_None"))));
	DestroyTestView(*this, UnnamedView);
	TestFalse(TEXT("Destroying the view named None unregisters its tab id"), FGlobalTabmanager::Get()->HasTabSpawner(UnnamedTabId));

	return !HasAnyErrors();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace TimingViewTests
{

/**
 * A feature that records its calls in an event log, with the state of the command list it binds into. Its context
 * menu entry, labelled with its name, goes at the After hook of "TimingViewMisc", where the view adds Trim and Save As.
 */
class FTimingViewTestFeature : public ITimingViewFeature
{
public:
	FTimingViewTestFeature(const FString& InName, const TSharedRef<TArray<FString>>& InEvents)
		: Name(InName)
		, Events(InEvents)
	{
	}

	/** State seen by the last BindCommands. */
	int32 NumBindCommandsCalls = 0;
	bool bBoundIntoViewCommandList = false;
	bool bGenericCommandsMappedAtBind = false;
	bool bDerivedCommandMappedAtBind = false;

	virtual void BindCommands(const TSharedRef<SBaseTimingView>& InView, FUICommandList& InCommandList) override
	{
		++NumBindCommandsCalls;
		Events->Add(TEXT("BindCommands:") + Name);
		bBoundIntoViewCommandList = InView->GetCommandList().Get() == &InCommandList;

		const FBaseTimingViewCommands& BaseCommands = FBaseTimingViewCommands::Get();
		bGenericCommandsMappedAtBind =
			InCommandList.IsActionMapped(BaseCommands.AutoHideEmptyTracks) &&
			InCommandList.IsActionMapped(BaseCommands.PanningOnScreenEdges) &&
			InCommandList.IsActionMapped(BaseCommands.ToggleSmoothZooming) &&
			InCommandList.IsActionMapped(BaseCommands.ToggleCompactMode) &&
			InCommandList.IsActionMapped(BaseCommands.QuickFind);
		bDerivedCommandMappedAtBind = TimingProfiler::FTimingViewCommands::IsRegistered() &&
			InCommandList.IsActionMapped(TimingProfiler::FTimingViewCommands::Get().AddPointAnnotation);
	}

	virtual void ExtendContextMenu(const TSharedRef<SBaseTimingView>& InView, TSharedRef<FExtender> InExtender) override
	{
		Events->Add(TEXT("ExtendContextMenu:") + Name);
		InExtender->AddMenuExtension("TimingViewMisc", EExtensionHook::After, nullptr, FMenuExtensionDelegate::CreateLambda(
			[EntryLabel = Name](FMenuBuilder& MenuBuilder)
			{
				MenuBuilder.AddMenuEntry(FText::FromString(EntryLabel), FText(), FSlateIcon(), FUIAction());
			}));
	}

private:
	const FString Name;
	const TSharedRef<TArray<FString>> Events;
};

/** The test view with a feature added before Construct. It records its BindCommands and ExtendContextMenu calls in the event log. */
class STimingViewFeatureTestView : public STimingViewTestView
{
public:
	SLATE_BEGIN_ARGS(STimingViewFeatureTestView) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, FName InViewName, const TSharedRef<TArray<FString>>& InEvents, const TSharedRef<ITimingViewFeature>& InFeature)
	{
		Events = InEvents;
		AddFeature(InFeature);
		STimingViewTestView::Construct(STimingViewTestView::FArguments(), InViewName);
	}

protected:
	virtual void BindCommands() override
	{
		Events->Add(TEXT("View.BindCommands:Begin"));
		STimingViewTestView::BindCommands();
		Events->Add(TEXT("View.BindCommands:End"));
	}

	virtual void ExtendContextMenu(TSharedRef<FExtender> Extender) override
	{
		Events->Add(TEXT("View.ExtendContextMenu"));
		STimingViewTestView::ExtendContextMenu(Extender);
	}

private:
	TSharedPtr<TArray<FString>> Events;
};

} // namespace TimingViewTests

// A feature added before Construct binds its commands inside BindCommands, after the generic commands and before the
// commands of the derived view; a feature added after Construct binds them at once, in AddFeature. Each time the
// context menu opens, the features extend it in the order they were added, before the view's ExtendContextMenu, so
// their entries at a hook the view also uses come first, in that order. The view calls no feature while it is
// destroyed, and releases its features.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimingViewFeaturesTest, TestNames::GetTimingInsightsName() + TEXT("TimingView.Features"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTimingViewFeaturesTest::RunTest(const FString& Parameters)
{
	using namespace TimingViewTests;

	// The view is not in a window, so the menu is built but cannot be shown.
	AddExpectedMessage(TEXT("Menu could not be pushed"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);

	TGuardValue<bool> DownSamplingGuard(FTimingEventsTrack::bUseDownSampling, FTimingEventsTrack::bUseDownSampling);
	FTimingViewTestExtender Extender;
	const TSharedRef<TArray<FString>> Events = MakeShared<TArray<FString>>();
	const TSharedRef<FTimingViewTestFeature> DeferredFeature = MakeShared<FTimingViewTestFeature>(TEXT("Test Feature Deferred"), Events);
	const TSharedRef<FTimingViewTestFeature> ImmediateFeature = MakeShared<FTimingViewTestFeature>(TEXT("Test Feature Immediate"), Events);

	TSharedPtr<STimingViewTestView> View = SNew(STimingViewFeatureTestView, TimingViewTestName, Events, DeferredFeature);
	View->Reset(true);
	TestEqualLists(*this, TEXT("Calls during Construct"), *Events,
		{ TEXT("View.BindCommands:Begin"), TEXT("BindCommands:Test Feature Deferred"), TEXT("View.BindCommands:End") });
	TestTrue(TEXT("The feature added before Construct binds into the view's command list"), DeferredFeature->bBoundIntoViewCommandList);
	TestTrue(TEXT("The feature added before Construct binds after the generic commands are mapped"), DeferredFeature->bGenericCommandsMappedAtBind);
	TestFalse(TEXT("The feature added before Construct binds before the derived view maps its commands"), DeferredFeature->bDerivedCommandMappedAtBind);

	Events->Reset();
	View->AddFeature(ImmediateFeature);
	TestEqualLists(*this, TEXT("Calls during AddFeature after Construct"), *Events, { TEXT("BindCommands:Test Feature Immediate") });
	TestTrue(TEXT("The feature added after Construct binds into the view's command list"), ImmediateFeature->bBoundIntoViewCommandList);
	TestTrue(TEXT("The feature added after Construct binds after the derived view maps its commands"), ImmediateFeature->bDerivedCommandMappedAtBind);
	TestEqual(TEXT("The feature added before Construct binds once"), DeferredFeature->NumBindCommandsCalls, 1);
	TestEqual(TEXT("The feature added after Construct binds once"), ImmediateFeature->NumBindCommandsCalls, 1);

	Events->Reset();
	View->ShowContextMenuForTest();
	TestEqualLists(*this, TEXT("Calls when the context menu opens"), *Events,
		{ TEXT("ExtendContextMenu:Test Feature Deferred"), TEXT("ExtendContextMenu:Test Feature Immediate"), TEXT("View.ExtendContextMenu") });
	if (TestTrue(TEXT("The extenders get the context menu"), Extender.ContextMenu.IsValid()))
	{
		const TArray<FString> Entries = DescribeMenuEntries(*Extender.ContextMenu, *Extender.ContextMenuLabels);
		AddInfo(FString::Printf(TEXT("Context menu with features: [%s]"), *FString::Join(Entries, TEXT(", "))));
		const int32 DeferredIndex = Entries.IndexOfByKey(FString(TEXT("Entry:Test Feature Deferred")));
		const int32 ImmediateIndex = Entries.IndexOfByKey(FString(TEXT("Entry:Test Feature Immediate")));
		const int32 TrimAndSaveAsIndex = Entries.IndexOfByKey(FString(TEXT("Cmd:TrimAndSaveAs")));
		TestTrue(TEXT("The features' entries come in the order the features were added, before the view's entry at the same hook"),
			DeferredIndex != INDEX_NONE && DeferredIndex < ImmediateIndex && ImmediateIndex < TrimAndSaveAsIndex);
	}

	Events->Reset();
	DestroyTestView(*this, View);
	TestEqual(TEXT("The view calls no feature while it is destroyed"), Events->Num(), 0);
	TestEqual(TEXT("The view releases the feature added before Construct"), DeferredFeature.GetSharedReferenceCount(), 1);
	TestEqual(TEXT("The view releases the feature added after Construct"), ImmediateFeature.GetSharedReferenceCount(), 1);
	TestFalse(TEXT("The Quick Find tab spawner is unregistered"), FGlobalTabmanager::Get()->HasTabSpawner(FTimingViewTestExtender::GetQuickFindTabId()));

	return !HasAnyErrors();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace TimingViewTests
{

static const FName GoToFrameTestViewName(TEXT("TimingViewGoToFrameAutomationTest"));

/**
 * A view with no TraceInsights subclass, as a plugin's view is. It can add the Go To Frame feature before Construct. It
 * records the commands of its context menu up to the end of the view's "TimingViewMisc" section.
 */
class SGoToFrameTestBaseView : public SBaseTimingView
{
public:
	SLATE_BEGIN_ARGS(SGoToFrameTestBaseView)
		{
			_Clipping = EWidgetClipping::ClipToBounds;
		}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, FName InViewName, bool bInAddGoToFrameBeforeConstruct)
	{
		if (bInAddGoToFrameBeforeConstruct)
		{
			AddFeature(MakeShared<TimingProfiler::FGoToFrameTimingViewFeature>());
		}
		SBaseTimingView::Construct(SBaseTimingView::FArguments(), InViewName);
	}

	/** Opens the context menu and returns the names of its commands, up to the end of the "TimingViewMisc" section. */
	TArray<FString> GetContextMenuCommandsForTest()
	{
		ContextMenuCommands.Reset();
		ShowContextMenu(FPointerEvent());
		return ContextMenuCommands;
	}

protected:
	virtual void ExtendContextMenu(TSharedRef<FExtender> Extender) override
	{
		Extender->AddMenuExtension("TimingViewMisc", EExtensionHook::After, nullptr, FMenuExtensionDelegate::CreateSP(this, &SGoToFrameTestBaseView::RecordContextMenuCommands));
	}

private:
	void RecordContextMenuCommands(FMenuBuilder& MenuBuilder)
	{
		for (const TSharedRef<const FMultiBlock>& Block : MenuBuilder.GetMultiBox()->GetBlocks())
		{
			if (const TSharedPtr<const FUICommandInfo> Action = Block->GetAction())
			{
				ContextMenuCommands.Add(Action->GetCommandName().ToString());
			}
		}
	}

	TArray<FString> ContextMenuCommands;
};

} // namespace TimingViewTests

// The public Go To Frame feature works on a view with no TraceInsights subclass, added before or after Construct: it
// maps the Go to Frame command of TimingViewCommands (Ctrl+G by default) into the view's command list, and its context
// menu entry comes between Quick Find and Go To Time.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimingViewGoToFrameFeatureTest, TestNames::GetTimingInsightsName() + TEXT("TimingView.GoToFrameFeature"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTimingViewGoToFrameFeatureTest::RunTest(const FString& Parameters)
{
	using namespace TimingViewTests;

	// The views are not in a window, so the menus are built but cannot be shown.
	AddExpectedMessage(TEXT("Menu could not be pushed"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2, false);

	TGuardValue<bool> DownSamplingGuard(FTimingEventsTrack::bUseDownSampling, FTimingEventsTrack::bUseDownSampling);
	for (const bool bAddBeforeConstruct : { true, false })
	{
		const TCHAR* What = bAddBeforeConstruct ? TEXT("Added before Construct") : TEXT("Added after Construct");
		TSharedPtr<SGoToFrameTestBaseView> View = SNew(SGoToFrameTestBaseView, GoToFrameTestViewName, bAddBeforeConstruct);
		View->Reset(true);
		if (!bAddBeforeConstruct)
		{
			View->AddFeature(MakeShared<TimingProfiler::FGoToFrameTimingViewFeature>());
		}

		const TSharedPtr<FUICommandList> CommandList = View->GetCommandList();
		if (TestTrue(FString::Printf(TEXT("%s: the view has a command list"), What), CommandList.IsValid())
			&& TestTrue(FString::Printf(TEXT("%s: TimingViewCommands is registered"), What), TimingProfiler::FTimingViewCommands::IsRegistered()))
		{
			const TSharedPtr<FUICommandInfo>& GoToFrame = TimingProfiler::FTimingViewCommands::Get().GoToFrame;
			TestTrue(FString::Printf(TEXT("%s: Go to Frame is mapped"), What), CommandList->IsActionMapped(GoToFrame));
			TestTrue(FString::Printf(TEXT("%s: Go to Frame default chord is Ctrl+G"), What),
				GoToFrame->GetDefaultChord(EMultipleKeyBindingIndex::Primary) == FInputChord(EModifierKey::Control, EKeys::G));
		}

		TestEqualLists(*this, What, View->GetContextMenuCommandsForTest(), { TEXT("QuickFind"), TEXT("GoToFrame"), TEXT("GoToTime") });

		const TWeakPtr<SGoToFrameTestBaseView> WeakView = View;
		View.Reset();
		TestFalse(FString::Printf(TEXT("%s: the view is destroyed"), What), WeakView.IsValid());
	}

	return !HasAnyErrors();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace TimingViewTests
{

/**
 * The names of the two test views. They are not the names of the views of the Insights windows, so extenders that
 * handle a view by its name ignore them.
 */
static const FName ServicesTestViewName(TEXT("TimingViewServicesAutomationTest"));
static const FName BaseViewTestName(TEXT("TimingViewBaseAutomationTest"));

/** An extender that records the commands of the context menu of one view, when the extenders extend that menu. */
class FBaseTimingViewTestExtender : public Timing::ITimingViewExtender
{
public:
	FBaseTimingViewTestExtender()
	{
		IModularFeatures::Get().RegisterModularFeature(Timing::TimingViewExtenderFeatureName, this);
	}

	virtual ~FBaseTimingViewTestExtender()
	{
		IModularFeatures::Get().UnregisterModularFeature(Timing::TimingViewExtenderFeatureName, this);
	}

	/** The view whose context menu is recorded. */
	const Timing::ITimingViewSession* View = nullptr;

	/** The names of the menu's commands, in menu order, when this extender is called; earlier extenders may have added some. */
	TArray<FString> ContextMenuCommands;
	int32 NumExtendGlobalContextMenuCalls = 0;

	virtual void OnBeginSession(Timing::ITimingViewSession& InSession) override {}
	virtual void OnEndSession(Timing::ITimingViewSession& InSession) override {}

	virtual bool ExtendGlobalContextMenu(Timing::ITimingViewSession& InSession, FMenuBuilder& InMenuBuilder) override
	{
		if (&InSession != View)
		{
			return false;
		}
		++NumExtendGlobalContextMenuCalls;
		ContextMenuCommands.Reset();
		for (const TSharedRef<const FMultiBlock>& Block : InMenuBuilder.GetMultiBox()->GetBlocks())
		{
			if (const TSharedPtr<const FUICommandInfo> Action = Block->GetAction())
			{
				ContextMenuCommands.Add(Action->GetCommandName().ToString());
			}
		}
		return false;
	}

	// The view calls an extender in simplified mode only if it allows it; the test needs the call.
	virtual bool IsAllowedInSimplifiedMode() const override
	{
		return true;
	}
};

/** A view with no service delegates and no override of a service. It gives the test access to the default services. */
class SBaseTimingViewServicesTestView : public SBaseTimingView
{
public:
	SLATE_BEGIN_ARGS(SBaseTimingViewServicesTestView)
		{
			_Clipping = EWidgetClipping::ClipToBounds;
		}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, FName InViewName)
	{
		SBaseTimingView::Construct(SBaseTimingView::FArguments(), InViewName);
	}

	bool IsDebugInfoEnabledForTest() const
	{
		return IsDebugInfoEnabled();
	}

	FName GetLogListingNameForTest() const
	{
		return GetLogListingName();
	}

	void LoadSettingsForTest(FSettings& OutSettings) const
	{
		LoadSettings(OutSettings);
	}

	double AlignAutoScrollStartTimeForTest(double DefaultStartTime) const
	{
		return AlignAutoScrollStartTime(DefaultStartTime);
	}

	void LoadGoToTimeSettingsForTest(FGoToTimeSettings& OutSettings) const
	{
		LoadGoToTimeSettings(OutSettings);
	}
};

/** The geometry the tests tick a view with: 800 x 600 at the screen origin, so that local and screen positions are equal. */
static FGeometry GetTestViewGeometry()
{
	return FGeometry::MakeRoot(FVector2f(800.0f, 600.0f), FSlateLayoutTransform());
}

static FString SettingsToString(const SBaseTimingView::FSettings& Settings)
{
	return FString::Printf(TEXT("DefaultZoomLevel=%g AutoHideEmptyTracks=%d AllowPanningOnScreenEdges=%d SmoothZooming=%d AutoScroll=%d AutoScrollFrameAlignment=%d AutoScrollViewportOffsetPercent=%g AutoScrollMinDelay=%g"),
		Settings.DefaultZoomLevel, Settings.bAutoHideEmptyTracks, Settings.bAllowPanningOnScreenEdges, Settings.bSmoothZooming, Settings.bAutoScroll,
		Settings.AutoScrollFrameAlignment, Settings.AutoScrollViewportOffsetPercent, Settings.AutoScrollMinDelay);
}

static FString GoToTimeSettingsToString(const SBaseTimingView::FGoToTimeSettings& Settings)
{
	return FString::Printf(TEXT("Time=%g TimeRangeDuration=%g ZoomTimingView=%d SelectTimeRange=%d"),
		Settings.Time, Settings.TimeRangeDuration, Settings.bZoomTimingView, Settings.bSelectTimeRange);
}

} // namespace TimingViewTests

// A view with no TraceInsights subclass, set up the way a window sets up a base view that it hosts directly: the Unreal
// Insights services as delegates, then the Go To Frame feature, then Reset(true). Its command list maps Go to Frame and
// Go to Time, but not Show Main Graph Track, as the view has no main graph track. Its context menu has the Quick Find,
// Go To Frame and Go To Time entries, once each and in this order, and no Trim and Save As entry. Reset loads the
// settings and Tick gets the analysis session, each through its delegate.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimingViewBaseViewTest, TestNames::GetTimingInsightsName() + TEXT("TimingView.BaseView"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTimingViewBaseViewTest::RunTest(const FString& Parameters)
{
	using namespace TimingViewTests;

	// The view is not in a window, so the menu is built but cannot be shown.
	AddExpectedMessage(TEXT("Menu could not be pushed"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);

	TGuardValue<bool> DownSamplingGuard(FTimingEventsTrack::bUseDownSampling, FTimingEventsTrack::bUseDownSampling);
	FBaseTimingViewTestExtender Extender;

	// Each delegate does what the matching STimingView override does; the load settings and session delegates also
	// count their calls. The test changes no setting and opens no Go To Time dialog, so the save delegates change no
	// stored value.
	const TSharedRef<int32> NumLoadSettingsCalls = MakeShared<int32>(0);
	const TSharedRef<int32> NumGetAnalysisSessionCalls = MakeShared<int32>(0);
	TSharedPtr<SBaseTimingView> View = SNew(SBaseTimingView, ServicesTestViewName)
		.SimplifiedMode(FInsightsManager::Get()->IsInSimplifiedMode())
		.OnGetAnalysisSession_Lambda([NumGetAnalysisSessionCalls]()
			{
				++(*NumGetAnalysisSessionCalls);
				return FInsightsManager::Get()->GetSession();
			})
		.OnIsDebugInfoEnabled_Lambda([]() { return FInsightsManager::Get()->IsDebugInfoEnabled(); })
		.OnGetLogListingName_Lambda([]() { return TimingProfiler::FTimingProfilerManager::Get()->GetLogListingName(); })
		.OnLoadSettings_Lambda([NumLoadSettingsCalls](SBaseTimingView::FSettings& OutSettings)
			{
				++(*NumLoadSettingsCalls);
				TimingProfiler::LoadTimingViewSettings(OutSettings);
			})
		.OnSaveSetting_Static(&TimingProfiler::SaveTimingViewSetting)
		.OnAlignAutoScrollStartTime_Static(&TimingProfiler::AlignAutoScrollStartTimeToFrame)
		.OnLoadGoToTimeSettings_Static(&TimingProfiler::LoadTimingViewGoToTimeSettings)
		.OnSaveGoToTimeSettings_Static(&TimingProfiler::SaveTimingViewGoToTimeSettings);
	View->AddFeature(MakeShared<TimingProfiler::FGoToFrameTimingViewFeature>());
	Extender.View = View.Get();

	TestEqual(TEXT("Construct loads no settings"), *NumLoadSettingsCalls, 0);
	View->Reset(true);
	TestEqual(TEXT("Reset loads the settings once, through the delegate"), *NumLoadSettingsCalls, 1);

	const TSharedPtr<FUICommandList> CommandList = View->GetCommandList();
	if (TestTrue(TEXT("The view has a command list"), CommandList.IsValid())
		&& TestTrue(TEXT("TimingViewCommands is registered"), TimingProfiler::FTimingViewCommands::IsRegistered()))
	{
		TestTrue(TEXT("Go to Frame is mapped"), CommandList->IsActionMapped(TimingProfiler::FTimingViewCommands::Get().GoToFrame));
		TestTrue(TEXT("Go to Time is mapped"), CommandList->IsActionMapped(FBaseTimingViewCommands::Get().GoToTime));
		TestFalse(TEXT("Show Main Graph Track is not mapped"), CommandList->IsActionMapped(FBaseTimingViewCommands::Get().ShowMainGraphTrack));
	}

	const FGeometry Geometry = GetTestViewGeometry();
	const int32 NumGetAnalysisSessionCallsBeforeTick = *NumGetAnalysisSessionCalls;
	View->Tick(Geometry, 0.0, 0.0f);
	TestTrue(TEXT("Tick gets the analysis session through the delegate"), *NumGetAnalysisSessionCalls > NumGetAnalysisSessionCallsBeforeTick);

	// A right click below the top docked tracks.
	const FVector2f ClickPosition(400.0f, 500.0f);
	View->OnMouseButtonDown(Geometry, FPointerEvent(0, ClickPosition, ClickPosition, TSet<FKey>({ EKeys::RightMouseButton }), EKeys::RightMouseButton, 0.0f, FModifierKeysState()));
	View->OnMouseButtonUp(Geometry, FPointerEvent(0, ClickPosition, ClickPosition, TSet<FKey>(), EKeys::RightMouseButton, 0.0f, FModifierKeysState()));
	if (TestEqual(TEXT("A right click opens the context menu"), Extender.NumExtendGlobalContextMenuCalls, 1))
	{
		AddInfo(FString::Printf(TEXT("Context menu commands: [%s]"), *FString::Join(Extender.ContextMenuCommands, TEXT(", "))));
		const TArray<FString> ViewCommands = { TEXT("QuickFind"), TEXT("GoToFrame"), TEXT("GoToTime") };
		TestStartsWith(*this, TEXT("Context menu commands"), Extender.ContextMenuCommands, ViewCommands);
		for (const FString& ViewCommand : ViewCommands)
		{
			const int32 Count = Extender.ContextMenuCommands.FilterByPredicate([&ViewCommand](const FString& Command) { return Command == ViewCommand; }).Num();
			TestEqual(FString::Printf(TEXT("Number of %s entries in the context menu"), *ViewCommand), Count, 1);
		}
		TestFalse(TEXT("The context menu has no Trim and Save As entry"), Extender.ContextMenuCommands.Contains(TEXT("TrimAndSaveAs")));
	}

	const FName QuickFindTabId(TEXT("InsightsQuickFind_") + ServicesTestViewName.ToString());
	TestTrue(TEXT("Construct registers the Quick Find tab spawner"), FGlobalTabmanager::Get()->HasTabSpawner(QuickFindTabId));
	const TWeakPtr<SBaseTimingView> WeakView = View;
	View.Reset();
	TestFalse(TEXT("The view is destroyed"), WeakView.IsValid());
	TestFalse(TEXT("The Quick Find tab spawner is unregistered"), FGlobalTabmanager::Get()->HasTabSpawner(QuickFindTabId));
	return !HasAnyErrors();
}

// Without the service delegates, a view with no TraceInsights subclass has no analysis session, no debug info box and
// no message log; its settings and Go To Time options keep the values they are loaded into, and it does no frame
// alignment. It resets and ticks without them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTimingViewBaseViewWithoutServicesTest, TestNames::GetTimingInsightsName() + TEXT("TimingView.BaseViewWithoutServices"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FTimingViewBaseViewWithoutServicesTest::RunTest(const FString& Parameters)
{
	using namespace TimingViewTests;

	TGuardValue<bool> DownSamplingGuard(FTimingEventsTrack::bUseDownSampling, FTimingEventsTrack::bUseDownSampling);
	TSharedPtr<SBaseTimingViewServicesTestView> View = SNew(SBaseTimingViewServicesTestView, BaseViewTestName);
	View->Reset(true);
	View->Tick(GetTestViewGeometry(), 0.0, 0.0f);

	TestFalse(TEXT("The view has no analysis session"), View->GetAnalysisSession().IsValid());
	TestFalse(TEXT("The view draws no debug info box"), View->IsDebugInfoEnabledForTest());
	TestEqual(TEXT("The view has no message log"), View->GetLogListingNameForTest(), FName(NAME_None));
	TestEqual(TEXT("The view does no frame alignment"), View->AlignAutoScrollStartTimeForTest(12.5), 12.5);

	// Values that differ from the defaults, so that a load that resets a member shows.
	SBaseTimingView::FSettings Settings;
	Settings.DefaultZoomLevel = 1.0;
	Settings.bAutoHideEmptyTracks = false;
	Settings.bAllowPanningOnScreenEdges = true;
	Settings.bSmoothZooming = true;
	Settings.bAutoScroll = true;
	Settings.AutoScrollFrameAlignment = -1;
	Settings.AutoScrollViewportOffsetPercent = -0.2;
	Settings.AutoScrollMinDelay = 1.5;
	const FString ExpectedSettings = SettingsToString(Settings);
	View->LoadSettingsForTest(Settings);
	TestEqual(TEXT("Loading the settings changes no member"), SettingsToString(Settings), ExpectedSettings);

	SBaseTimingView::FGoToTimeSettings GoToTimeSettings;
	GoToTimeSettings.Time = 2.0;
	GoToTimeSettings.TimeRangeDuration = 3.0;
	GoToTimeSettings.bZoomTimingView = false;
	GoToTimeSettings.bSelectTimeRange = false;
	const FString ExpectedGoToTimeSettings = GoToTimeSettingsToString(GoToTimeSettings);
	View->LoadGoToTimeSettingsForTest(GoToTimeSettings);
	TestEqual(TEXT("Loading the Go To Time options changes no member"), GoToTimeSettingsToString(GoToTimeSettings), ExpectedGoToTimeSettings);

	const FName QuickFindTabId(TEXT("InsightsQuickFind_") + BaseViewTestName.ToString());
	TestTrue(TEXT("Construct registers the Quick Find tab spawner"), FGlobalTabmanager::Get()->HasTabSpawner(QuickFindTabId));
	const TWeakPtr<SBaseTimingViewServicesTestView> WeakView = View;
	View.Reset();
	TestFalse(TEXT("The view is destroyed"), WeakView.IsValid());
	TestFalse(TEXT("The Quick Find tab spawner is unregistered"), FGlobalTabmanager::Get()->HasTabSpawner(QuickFindTabId));
	return !HasAnyErrors();
}

} // namespace UE::Insights::Automation

#endif // WITH_AUTOMATION_TESTS
