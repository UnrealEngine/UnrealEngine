// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"

#include "Framework/Commands/UICommandList.h"
#include "HAL/PlatformTime.h"
#include "Framework/Docking/TabManager.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Views/STreeView.h"

// TraceServices
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/TimingProfiler.h"

// TraceInsightsCore
#include "InsightsCore/Filter/ViewModels/FilterConfigurator.h"
#include "InsightsCore/Filter/ViewModels/FilterConfiguratorNode.h"
#include "InsightsCore/Filter/ViewModels/Filters.h"
#include "InsightsCore/Timing/Widgets/BaseTimingViewCommands.h"

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/IUnrealInsightsModule.h"
#include "Insights/Tests/TimingProfilerTests.h"
#include "Insights/TimingProfiler/TimingProfilerManager.h"
#include "Insights/TimingProfiler/Tracks/CpuTimingTrack.h"
#include "Insights/TimingProfiler/ViewModels/ThreadTimingSharedState.h"
#include "Insights/TimingProfiler/Widgets/STimingProfilerWindow.h"
#include "Insights/ViewModels/ThreadTrackEvent.h"
#include "Insights/Widgets/STimingView.h"

#include <limits>

#if WITH_AUTOMATION_TESTS

namespace UE::Insights::Automation::QuickFindTests
{

using namespace UE::Insights::TimingProfiler;

////////////////////////////////////////////////////////////////////////////////////////////////////

/** A CPU timing event read from the analysis session, independently of the Timing view. */
struct FCpuEvent
{
	double StartTime = 0.0;
	double EndTime = 0.0;
	uint32 Depth = 0;
	uint32 TimerIndex = 0;
	uint32 TimerId = 0;
	FString TimerName;
	FString TrackName;

	double GetDuration() const
	{
		return EndTime - StartTime;
	}
};

using FEventPredicate = TFunction<bool(const FCpuEvent&)>;

////////////////////////////////////////////////////////////////////////////////////////////////////

/** Presents a CPU event to a filter with the keys and data types that CPU tracks use. */
class FCpuEventFilterContext : public FBaseFilterContext
{
public:
	explicit FCpuEventFilterContext(const FCpuEvent& InEvent)
		: Event(InEvent)
	{
	}

	virtual bool HasData(int32 Key) const override
	{
		return GetDataType(Key) != EFilterDataType::Void;
	}

	virtual EFilterDataType GetDataType(int32 Key) const override
	{
		switch (static_cast<EFilterField>(Key))
		{
		case EFilterField::StartTime:
		case EFilterField::EndTime:
		case EFilterField::Duration:
			return EFilterDataType::Double;
		case EFilterField::TrackName:
			return EFilterDataType::String;
		case EFilterField::TimerId:
		case EFilterField::TimerName:
		case EFilterField::Metadata:
			return EFilterDataType::Int64;
		default:
			return EFilterDataType::Void;
		}
	}

	virtual int64 GetDataAsInt64(int32 Key) const override
	{
		const EFilterField Field = static_cast<EFilterField>(Key);
		if (Field == EFilterField::TimerId || Field == EFilterField::TimerName)
		{
			return static_cast<int64>(Event.TimerId);
		}
		if (Field == EFilterField::Metadata)
		{
			return static_cast<int64>(Event.TimerIndex);
		}
		return 0;
	}

	virtual double GetDataAsDouble(int32 Key) const override
	{
		switch (static_cast<EFilterField>(Key))
		{
		case EFilterField::StartTime:
			return Event.StartTime;
		case EFilterField::EndTime:
			return Event.EndTime;
		case EFilterField::Duration:
			return Event.GetDuration();
		default:
			return 0.0;
		}
	}

	virtual const FString& GetDataAsString(int32 Key) const override
	{
		return static_cast<EFilterField>(Key) == EFilterField::TrackName ? Event.TrackName : EmptyString;
	}

private:
	const FCpuEvent& Event;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<STimingView> GetTimingView()
{
	TSharedPtr<FTimingProfilerManager> TimingProfilerManager = FTimingProfilerManager::Get();
	TSharedPtr<STimingProfilerWindow> ProfilerWindow = TimingProfilerManager.IsValid() ? TimingProfilerManager->GetProfilerWindow() : nullptr;
	return ProfilerWindow.IsValid() ? ProfilerWindow->GetTimingView() : nullptr;
}

/** Reads every event of every visible CPU track, sorted by start time. */
TArray<FCpuEvent> ReadVisibleCpuEvents(const STimingView& TimingView)
{
	TArray<FCpuEvent> Events;

	TSharedPtr<const TraceServices::IAnalysisSession> Session = FInsightsManager::Get()->GetSession();
	TSharedPtr<FThreadTimingSharedState> ThreadTimingSharedState = TimingView.GetThreadTimingSharedState();
	if (!Session.IsValid() || !ThreadTimingSharedState.IsValid())
	{
		return Events;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());
	const TraceServices::ITimingProfilerProvider* TimingProfilerProvider = TraceServices::ReadTimingProfilerProvider(*Session.Get());
	if (TimingProfilerProvider == nullptr)
	{
		return Events;
	}

	const TraceServices::ITimingProfilerTimerReader& TimerReader = TimingProfilerProvider->GetTimerReader();

	for (const TPair<uint32, TSharedPtr<FCpuTimingTrack>>& Entry : ThreadTimingSharedState->GetAllCpuTracks())
	{
		const TSharedPtr<FCpuTimingTrack>& Track = Entry.Value;
		uint32 TimelineIndex = 0;
		if (!Track.IsValid() || !Track->IsVisible() || !TimingProfilerProvider->GetCpuThreadTimelineIndex(Track->GetThreadId(), TimelineIndex))
		{
			continue;
		}

		const FString& TrackName = Track->GetName();
		TimingProfilerProvider->ReadTimeline(TimelineIndex,
			[&Events, &TimerReader, &TrackName](const TraceServices::ITimingProfilerProvider::Timeline& Timeline)
			{
				Timeline.EnumerateEvents(std::numeric_limits<double>::lowest(), std::numeric_limits<double>::max(),
					[&Events, &TimerReader, &TrackName](double EventStartTime, double EventEndTime, uint32 EventDepth, const TraceServices::FTimingProfilerEvent& Event)
					{
						const TraceServices::FTimingProfilerTimer* Timer = TimerReader.GetTimer(Event.TimerIndex);
						FCpuEvent& CpuEvent = Events.AddDefaulted_GetRef();
						CpuEvent.StartTime = EventStartTime;
						CpuEvent.EndTime = EventEndTime;
						CpuEvent.Depth = EventDepth;
						CpuEvent.TimerIndex = Event.TimerIndex;
						CpuEvent.TimerId = Timer != nullptr ? Timer->Id : ~0u;
						CpuEvent.TimerName = (Timer != nullptr && Timer->Name != nullptr) ? FString(Timer->Name) : FString();
						CpuEvent.TrackName = TrackName;
						return TraceServices::EEventEnumerate::Continue;
					});
			});
	}

	Events.StableSort([](const FCpuEvent& A, const FCpuEvent& B) { return A.StartTime < B.StartTime; });
	return Events;
}

TArray<FCpuEvent> SelectEvents(const TArray<FCpuEvent>& Events, const FEventPredicate& Predicate)
{
	return Events.FilterByPredicate([&Predicate](const FCpuEvent& Event) { return Predicate(Event); });
}

int32 CountEvents(const TArray<FCpuEvent>& Events, const FEventPredicate& Predicate)
{
	int32 Count = 0;
	for (const FCpuEvent& Event : Events)
	{
		if (Predicate(Event))
		{
			++Count;
		}
	}
	return Count;
}

/** Values halfway between consecutive distinct input values, so a threshold never equals an event value. */
TArray<double> GetMidpoints(TArray<double> Values)
{
	Values.Sort();
	TArray<double> Midpoints;
	for (int32 Index = 1; Index < Values.Num(); ++Index)
	{
		if (Values[Index] > Values[Index - 1])
		{
			Midpoints.Add((Values[Index] + Values[Index - 1]) * 0.5);
		}
	}
	return Midpoints;
}

/** At most MaxCount thresholds, spread evenly over the gaps between distinct values. */
TArray<double> GetThresholds(TArray<double> Values, int32 MaxCount)
{
	const TArray<double> Midpoints = GetMidpoints(MoveTemp(Values));
	if (Midpoints.Num() <= MaxCount)
	{
		return Midpoints;
	}
	TArray<double> Thresholds;
	for (int32 Index = 0; Index < MaxCount; ++Index)
	{
		Thresholds.Add(Midpoints[(Index * (Midpoints.Num() - 1)) / (MaxCount - 1)]);
	}
	return Thresholds;
}

/** A threshold between the values below and above the given fraction of the sorted values. */
double GetPercentileThreshold(TArray<double> Values, double Fraction)
{
	Values.Sort();
	if (Values.Num() < 2)
	{
		return 0.0;
	}
	const int32 Index = FMath::Clamp(FMath::FloorToInt32(Fraction * Values.Num()), 1, Values.Num() - 1);
	return (Values[Index - 1] + Values[Index]) * 0.5;
}

/** Formats seconds without a unit or exponent, as the time filter fields accept. */
FString FormatSeconds(double Seconds)
{
	return FString::Printf(TEXT("%.9f"), Seconds);
}

/** Counts the visible CPU events per track name, most events first. */
TArray<TPair<FString, int32>> GetTracksByEventCount(const TArray<FCpuEvent>& Events)
{
	TMap<FString, int32> Counts;
	for (const FCpuEvent& Event : Events)
	{
		++Counts.FindOrAdd(Event.TrackName);
	}
	TArray<TPair<FString, int32>> Tracks = Counts.Array();
	Tracks.Sort([](const TPair<FString, int32>& A, const TPair<FString, int32>& B) { return A.Value > B.Value; });
	return Tracks;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

/** The trace these tests are written against; the viewer-mode test run opens it by default. */
FString GetFixturePath()
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineDir(), TEXT("Source/Programs/AutomationTool/Insights/Resources/ViewerMode.utrace")));
}

bool IsFixtureSession(const TraceServices::IAnalysisSession& Session)
{
	return FPaths::GetCleanFilename(Session.GetName()).Equals(FPaths::GetCleanFilename(GetFixturePath()), ESearchCase::IgnoreCase);
}

bool IsFixtureReady()
{
	TSharedPtr<const TraceServices::IAnalysisSession> Session = FInsightsManager::Get()->GetSession();
	if (!Session.IsValid() || !IsFixtureSession(*Session) || !Session->IsAnalysisComplete())
	{
		return false;
	}
	TSharedPtr<STimingView> TimingView = GetTimingView();
	TSharedPtr<FThreadTimingSharedState> ThreadTimingSharedState = TimingView.IsValid() ? TimingView->GetThreadTimingSharedState() : nullptr;
	return ThreadTimingSharedState.IsValid() && ThreadTimingSharedState->GetAllCpuTracks().Num() > 0;
}

/**
 * Runs the test body once the fixture is analyzed and its CPU tracks exist, opening the fixture first if
 * an earlier test left another trace open. The test object outlives its latent commands.
 */
void RunWithFixture(FAutomationTestBase& Test, TFunction<void()> Body)
{
	constexpr double TimeoutSeconds = 120.0;
	FAutomationTestBase* TestPtr = &Test;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([TestPtr, Body = MoveTemp(Body), StartTime = FPlatformTime::Seconds(), bOpenRequested = false]() mutable
		{
			if (IsFixtureReady())
			{
				Body();
				return true;
			}

			TSharedPtr<const TraceServices::IAnalysisSession> Session = FInsightsManager::Get()->GetSession();
			if (!bOpenRequested && (!Session.IsValid() || !IsFixtureSession(*Session)))
			{
				TestPtr->AddInfo(FString::Printf(TEXT("Opening %s"), *GetFixturePath()));
				FModuleManager::LoadModuleChecked<IUnrealInsightsModule>("TraceInsights").StartAnalysisForTraceFile(*GetFixturePath());
				bOpenRequested = true;
			}

			if (FPlatformTime::Seconds() - StartTime > TimeoutSeconds)
			{
				TestPtr->AddError(FString::Printf(TEXT("The fixture was not ready within %.0f seconds"), TimeoutSeconds));
				return true;
			}
			return false;
		}));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

/** The fixture facts every Quick Find test relies on, with clear failures when the trace lacks them. */
struct FFixture
{
	TSharedPtr<STimingView> TimingView;
	TArray<FCpuEvent> Events;
	FString GameThreadTrack;
	FString SecondTrack;
	FString ThirdTrack;
	uint32 LoadModuleTimerId = 0;

	bool Init(FAutomationTestBase& Test)
	{
		TimingView = GetTimingView();
		if (!Test.TestTrue(TEXT("The Timing view exists"), TimingView.IsValid()))
		{
			return false;
		}

		Events = ReadVisibleCpuEvents(*TimingView);
		if (!Test.TestTrue(TEXT("The trace has visible CPU events"), Events.Num() > 0))
		{
			return false;
		}

		const FCpuEvent* LoadModuleEvent = Events.FindByPredicate([](const FCpuEvent& Event) { return Event.TimerName == TEXT("LoadModule"); });
		if (!Test.TestNotNull(TEXT("The trace has LoadModule events"), LoadModuleEvent))
		{
			return false;
		}
		LoadModuleTimerId = LoadModuleEvent->TimerId;

		for (const TPair<FString, int32>& Track : GetTracksByEventCount(Events))
		{
			if (Track.Key == TEXT("GameThread"))
			{
				GameThreadTrack = Track.Key;
			}
			else if (SecondTrack.IsEmpty())
			{
				SecondTrack = Track.Key;
			}
			else if (ThirdTrack.IsEmpty())
			{
				ThirdTrack = Track.Key;
			}
		}
		const bool bHasTracks = Test.TestFalse(TEXT("The trace has a GameThread track"), GameThreadTrack.IsEmpty())
			&& Test.TestFalse(TEXT("The trace has at least two other CPU tracks with events"), ThirdTrack.IsEmpty());
		if (bHasTracks)
		{
			Test.AddInfo(FString::Printf(TEXT("Fixture tracks: '%s', '%s', '%s'; LoadModule timer id %u"), *GameThreadTrack, *SecondTrack, *ThirdTrack, LoadModuleTimerId));
		}
		return bHasTracks;
	}

	TArray<double> GetValues(const FEventPredicate& Predicate, TFunctionRef<double(const FCpuEvent&)> Value) const
	{
		TArray<double> Values;
		for (const FCpuEvent& Event : Events)
		{
			if (Predicate(Event))
			{
				Values.Add(Value(Event));
			}
		}
		return Values;
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/** Drives the Timing view's Quick Find through its widget, and restores the view afterwards. */
class FQuickFindDriver
{
public:
	explicit FQuickFindDriver(STimingView& InTimingView)
		: TimingView(InTimingView)
	{
	}

	~FQuickFindDriver()
	{
		if (Root.IsValid())
		{
			ClearFilters();
			Root->ClearChildren();
		}
		TimingView.SelectTimingEvent(nullptr, false);
		TimingView.CloseQuickFindTab();
	}

	/** Opens Quick Find as its command (Ctrl+F) does, then finds the widget's filter tree and buttons. */
	bool Open(FAutomationTestBase& Test)
	{
		const TSharedPtr<FUICommandList> CommandList = TimingView.GetCommandList();
		if (!Test.TestTrue(TEXT("The Timing view has a command list"), CommandList.IsValid())
			|| !Test.TestTrue(TEXT("The Quick Find command runs"), CommandList->ExecuteAction(FBaseTimingViewCommands::Get().QuickFind.ToSharedRef())))
		{
			return false;
		}
		// The view names its Quick Find tab after itself, with a number if that id is taken.
		const FString TabIdBase = TEXT("InsightsQuickFind_") + TimingView.GetName().ToString();
		TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FName(TabIdBase)));
		for (int32 Suffix = 1; !Tab.IsValid() && Suffix < 10; ++Suffix)
		{
			Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FName(FString::Printf(TEXT("%s_%d"), *TabIdBase, Suffix))));
		}
		const TSharedPtr<SWidget> QuickFind = Tab.IsValid() ? FindWidget(Tab->GetContent(), FName(TEXT("SQuickFind"))) : nullptr;
		if (!Test.TestTrue(TEXT("The Quick Find tab opens"), Tab.IsValid()) || !Test.TestTrue(TEXT("The Quick Find tab shows Quick Find"), QuickFind.IsValid()))
		{
			return false;
		}
		const TSharedPtr<SWidget> Tree = FindWidget(QuickFind.ToSharedRef(), FName(TEXT("STreeView<FFilterConfiguratorNodePtr>")));
		if (Tree.IsValid())
		{
			TArrayView<const FFilterConfiguratorNodePtr> RootItems = StaticCastSharedPtr<STreeView<FFilterConfiguratorNodePtr>>(Tree)->GetRootItems();
			Root = RootItems.Num() > 0 ? RootItems[0] : nullptr;
		}
		for (const TCHAR* Name : { TEXT("Find First"), TEXT("Find Previous"), TEXT("Find Next"), TEXT("Find Last"), TEXT("Apply Filter"), TEXT("Clear Filters") })
		{
			const TSharedPtr<SWidget> Button = FindButton(QuickFind.ToSharedRef(), Name);
			if (Test.TestTrue(FString::Printf(TEXT("Quick Find has a %s button"), Name), Button.IsValid()))
			{
				Buttons.Add(Name, StaticCastSharedPtr<SButton>(Button));
			}
		}
		if (!Test.TestTrue(TEXT("Quick Find has a filter tree with a root group"), Root.IsValid()) || Buttons.Num() < 6)
		{
			return false;
		}
		ClearFilters();
		TimingView.SelectTimingEvent(nullptr, false);
		ResetTree(EFilterGroupOperator::And);
		return true;
	}

	FFilterConfiguratorNodePtr GetRoot()
	{
		return Root;
	}

	void ResetTree(EFilterGroupOperator RootOperator)
	{
		Root->ClearChildren();
		SetGroupOperator(*Root, RootOperator);
	}

	static void SetGroupOperator(FFilterConfiguratorNode& Node, EFilterGroupOperator Operator)
	{
		for (const TSharedPtr<FFilterGroupOperator>& GroupOperator : Node.GetFilterGroupOperators())
		{
			if (GroupOperator->GetType() == Operator)
			{
				Node.SetSelectedFilterGroupOperator(GroupOperator);
				return;
			}
		}
	}

	/** Adds a group as the Add Group button does. */
	FFilterConfiguratorNodePtr AddGroup(const FFilterConfiguratorNodePtr& Parent, EFilterGroupOperator Operator)
	{
		FFilterConfiguratorNodePtr Group = MakeShared<FFilterConfiguratorNode>(true);
		Group->SetAvailableFilters(Parent->GetAvailableFilters());
		SetGroupOperator(*Group, Operator);
		Parent->AddChildAndSetParent(Group);
		return Group;
	}

	/** Adds a filter node as the Add Filter button does, then picks its type and operator and commits its value. */
	FFilterConfiguratorNodePtr AddFilter(const FFilterConfiguratorNodePtr& Parent, EFilterField Field, EFilterOperator Operator, const FString& Value)
	{
		FFilterConfiguratorNodePtr Node = MakeShared<FFilterConfiguratorNode>(false);
		Node->SetAvailableFilters(Parent->GetAvailableFilters());
		for (const TSharedPtr<FFilter>& Filter : *Parent->GetAvailableFilters())
		{
			if (Filter.IsValid() && Filter->GetKey() == static_cast<int32>(Field))
			{
				Node->SetSelectedFilter(Filter);
				break;
			}
		}
		for (const TSharedPtr<IFilterOperator>& FilterOperator : *Node->GetAvailableFilterOperators())
		{
			if (FilterOperator->GetKey() == Operator)
			{
				Node->SetSelectedFilterOperator(FilterOperator);
				break;
			}
		}
		Node->SetTextBoxValue(Value);
		Parent->AddChildAndSetParent(Node);
		return Node;
	}

	void FindFirst() { Click(TEXT("Find First")); }
	void FindNext() { Click(TEXT("Find Next")); }
	void FindPrevious() { Click(TEXT("Find Previous")); }
	void FindLast() { Click(TEXT("Find Last")); }
	void ApplyFilter() { Click(TEXT("Apply Filter")); }
	void ClearFilters() { Click(TEXT("Clear Filters")); }

	STimingView& GetTimingView()
	{
		return TimingView;
	}

private:
	void Click(const TCHAR* Name)
	{
		if (const TSharedPtr<SButton>* Button = Buttons.Find(Name))
		{
			(*Button)->SimulateClick();
		}
	}

	static TSharedPtr<SWidget> FindWidget(const TSharedRef<SWidget>& Widget, const FName& Type)
	{
		if (Widget->GetType() == Type)
		{
			return Widget;
		}
		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			if (TSharedPtr<SWidget> Found = FindWidget(Children->GetChildAt(Index), Type))
			{
				return Found;
			}
		}
		return nullptr;
	}

	/** Quick Find's button tooltips start with the button's name. */
	static TSharedPtr<SWidget> FindButton(const TSharedRef<SWidget>& Widget, const TCHAR* Name)
	{
		if (Widget->GetType() == FName(TEXT("SButton")))
		{
			const TSharedPtr<IToolTip> ToolTip = Widget->GetToolTip();
			if (ToolTip.IsValid() && ToolTip->AsWidget()->GetType() == FName(TEXT("SToolTip"))
				&& StaticCastSharedRef<SToolTip>(ToolTip->AsWidget())->GetTextTooltip().ToString().StartsWith(FString(Name) + TEXT("\n")))
			{
				return Widget;
			}
		}
		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			if (TSharedPtr<SWidget> Found = FindButton(Children->GetChildAt(Index), Name))
			{
				return Found;
			}
		}
		return nullptr;
	}

	STimingView& TimingView;
	FFilterConfiguratorNodePtr Root;
	TMap<FString, TSharedPtr<SButton>> Buttons;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/** Checks that the selected event is a CPU event matching the filter with the expected start time. */
void TestSelectedEvent(FAutomationTestBase& Test, const FString& What, STimingView& TimingView, const TArray<FCpuEvent>& Matches, double ExpectedStartTime)
{
	TSharedPtr<const ITimingEvent> Selected = TimingView.GetSelectedEvent();
	if (!Test.TestTrue(FString::Printf(TEXT("%s: an event is selected"), *What), Selected.IsValid()))
	{
		return;
	}
	if (!Test.TestTrue(FString::Printf(TEXT("%s: the selected event is on a CPU track"), *What), Selected->Is<FThreadTrackEvent>()))
	{
		return;
	}

	const FThreadTrackEvent& SelectedEvent = Selected->As<FThreadTrackEvent>();
	// Exact: events on this trace can start microseconds apart.
	Test.TestEqual(FString::Printf(TEXT("%s: start time of the selected event"), *What), SelectedEvent.GetStartTime(), ExpectedStartTime, 0.0);

	const FString& SelectedTrack = SelectedEvent.GetTrack()->GetName();
	const bool bIsMatch = Matches.ContainsByPredicate([&SelectedEvent, &SelectedTrack](const FCpuEvent& Match)
		{
			return Match.StartTime == SelectedEvent.GetStartTime()
				&& Match.EndTime == SelectedEvent.GetEndTime()
				&& Match.TimerId == SelectedEvent.GetTimerId()
				&& Match.TrackName == SelectedTrack;
		});
	Test.TestTrue(FString::Printf(TEXT("%s: the selected event (%s on %s, %.6f s) matches the filter"), *What, *FString::FromInt(SelectedEvent.GetTimerId()), *SelectedTrack, SelectedEvent.GetStartTime()), bIsMatch);

	const double ViewStart = TimingView.GetViewport().GetStartTime();
	const double ViewEnd = TimingView.GetViewport().GetEndTime();
	if (SelectedEvent.GetStartTime() > ViewEnd || SelectedEvent.GetEndTime() < ViewStart)
	{
		Test.AddInfo(FString::Printf(TEXT("%s: the selected event is outside the visible range [%.6f, %.6f] (diagnostic only)"), *What, ViewStart, ViewEnd));
	}
}

/** Runs Find Next, Find Next, Find First, Find Last and Find Previous, checking each against the expected matches. */
void TestNavigation(FAutomationTestBase& Test, FQuickFindDriver& Driver, const TArray<FCpuEvent>& Matches)
{
	TArray<double> Starts;
	for (const FCpuEvent& Match : Matches)
	{
		Starts.AddUnique(Match.StartTime);
	}
	Starts.Sort();
	if (!Test.TestTrue(TEXT("The filter matches events with at least three distinct start times"), Starts.Num() >= 3))
	{
		return;
	}

	STimingView& TimingView = Driver.GetTimingView();
	TimingView.SelectTimingEvent(nullptr, false);

	Driver.FindNext();
	TestSelectedEvent(Test, TEXT("Find Next with nothing selected"), TimingView, Matches, Starts[0]);

	Driver.FindNext();
	TestSelectedEvent(Test, TEXT("Find Next again"), TimingView, Matches, Starts[1]);

	Driver.FindFirst();
	TestSelectedEvent(Test, TEXT("Find First"), TimingView, Matches, Starts[0]);

	Driver.FindLast();
	TestSelectedEvent(Test, TEXT("Find Last"), TimingView, Matches, Starts.Last());

	Driver.FindPrevious();
	TestSelectedEvent(Test, TEXT("Find Previous after Find Last"), TimingView, Matches, Starts[Starts.Num() - 2]);
}

/** Applies the filter and checks the result for every visible CPU event against the expected predicate. */
void TestApplyFilter(FAutomationTestBase& Test, const FString& What, FQuickFindDriver& Driver, const TArray<FCpuEvent>& Events, const FEventPredicate& Expected)
{
	Driver.ApplyFilter();

	TSharedPtr<FFilterConfigurator> Applied = Driver.GetTimingView().GetFilterConfigurator();
	if (!Test.TestTrue(FString::Printf(TEXT("%s: Apply Filter sets a filter on the Timing view"), *What), Applied.IsValid()))
	{
		return;
	}

	int32 MatchCount = 0;
	int32 Mismatches = 0;
	for (const FCpuEvent& Event : Events)
	{
		const bool bExpected = Expected(Event);
		const bool bActual = Applied->ApplyFilters(FCpuEventFilterContext(Event));
		MatchCount += bExpected ? 1 : 0;
		if (bExpected != bActual && Mismatches++ < 5)
		{
			Test.AddError(FString::Printf(TEXT("%s: %s (%s on %s, %.6f s to %.6f s) should be %s"), *What, *Event.TimerName,
				*FString::FromInt(Event.TimerId), *Event.TrackName, Event.StartTime, Event.EndTime, bExpected ? TEXT("filtered in") : TEXT("faded out")));
		}
	}
	Test.TestEqual(FString::Printf(TEXT("%s: events whose filter result differs from the expected one"), *What), Mismatches, 0);
	Test.TestTrue(FString::Printf(TEXT("%s: the filter keeps some events and fades others (%d of %d kept)"), *What, MatchCount, Events.Num()),
		MatchCount > 0 && MatchCount < Events.Num());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

/** Start-time threshold and duration threshold that each exclude events the other one keeps (All Of with LoadModule on GameThread). */
struct FStartAndDuration
{
	double StartAfter = 0.0;
	double LongerThan = 0.0;
	int32 Matches = 0;
};

bool PickStartAndDuration(FAutomationTestBase& Test, const FFixture& Fixture, const FEventPredicate& Base, int32 MinMatches, FStartAndDuration& OutPick)
{
	constexpr int32 MaxThresholds = 16;
	const TArray<FCpuEvent> BaseEvents = SelectEvents(Fixture.Events, Base);
	const TArray<double> StartThresholds = GetThresholds(Fixture.GetValues(Base, [](const FCpuEvent& Event) { return Event.StartTime; }), MaxThresholds);
	const TArray<double> DurationThresholds = GetThresholds(Fixture.GetValues(Base, [](const FCpuEvent& Event) { return Event.GetDuration(); }), MaxThresholds);

	for (const double StartAfter : StartThresholds)
	{
		for (const double LongerThan : DurationThresholds)
		{
			int32 Matches = 0;
			int32 ExcludedOnlyByStart = 0;
			int32 ExcludedOnlyByDuration = 0;
			for (const FCpuEvent& Event : BaseEvents)
			{
				const bool bStartsAfter = Event.StartTime > StartAfter;
				const bool bIsLonger = Event.GetDuration() > LongerThan;
				Matches += (bStartsAfter && bIsLonger) ? 1 : 0;
				ExcludedOnlyByStart += (!bStartsAfter && bIsLonger) ? 1 : 0;
				ExcludedOnlyByDuration += (bStartsAfter && !bIsLonger) ? 1 : 0;
			}
			if (Matches >= MinMatches && ExcludedOnlyByStart > 0 && ExcludedOnlyByDuration > 0 && Matches > OutPick.Matches)
			{
				OutPick.StartAfter = StartAfter;
				OutPick.LongerThan = LongerThan;
				OutPick.Matches = Matches;
			}
		}
	}

	if (!Test.TestTrue(TEXT("The fixture allows start and duration thresholds that each exclude an event the other keeps"), OutPick.Matches >= MinMatches))
	{
		return false;
	}
	Test.AddInfo(FString::Printf(TEXT("Chosen values: Start Time > %s s, Duration > %s s (%d matches)"),
		*FormatSeconds(OutPick.StartAfter), *FormatSeconds(OutPick.LongerThan), OutPick.Matches));
	return true;
}

/** The start time that splits the given track's events in half. */
double GetMedianStart(const FFixture& Fixture, const FString& TrackName)
{
	return GetPercentileThreshold(Fixture.GetValues([&TrackName](const FCpuEvent& Event) { return Event.TrackName == TrackName; },
		[](const FCpuEvent& Event) { return Event.StartTime; }), 0.5);
}

/** The end time that splits all visible events in half. */
double GetMedianEnd(const FFixture& Fixture)
{
	return GetPercentileThreshold(Fixture.GetValues([](const FCpuEvent&) { return true; }, [](const FCpuEvent& Event) { return Event.EndTime; }), 0.5);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickFindNavigationOneFilterNode, TestNames::GetTimingInsightsName() + TEXT("QuickFind.Navigation.OneFilterNode"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FQuickFindNavigationOneFilterNode::RunTest(const FString& Parameters)
{
	RunWithFixture(*this, [this]()
	{
		FFixture Fixture;
		if (!Fixture.Init(*this))
		{
			return;
		}
		FQuickFindDriver Driver(*Fixture.TimingView);
		if (!Driver.Open(*this))
		{
			return;
		}

		const uint32 TimerId = Fixture.LoadModuleTimerId;
		Driver.AddFilter(Driver.GetRoot(), EFilterField::TimerId, EFilterOperator::Eq, FString::FromInt(TimerId));

		TestNavigation(*this, Driver, SelectEvents(Fixture.Events, [TimerId](const FCpuEvent& Event) { return Event.TimerId == TimerId; }));
		return;
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickFindNavigationAllOfTwoGroups, TestNames::GetTimingInsightsName() + TEXT("QuickFind.Navigation.AllOfTwoGroups"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FQuickFindNavigationAllOfTwoGroups::RunTest(const FString& Parameters)
{
	RunWithFixture(*this, [this]()
	{
		FFixture Fixture;
		if (!Fixture.Init(*this))
		{
			return;
		}

		const FString GameThread = Fixture.GameThreadTrack;
		const FEventPredicate IsLoadModuleOnGameThread = [GameThread](const FCpuEvent& Event)
		{
			return Event.TrackName == GameThread && Event.TimerName == TEXT("LoadModule");
		};
		FStartAndDuration Pick;
		if (!PickStartAndDuration(*this, Fixture, IsLoadModuleOnGameThread, 3, Pick))
		{
			return;
		}

		FQuickFindDriver Driver(*Fixture.TimingView);
		if (!Driver.Open(*this))
		{
			return;
		}
		FFilterConfiguratorNodePtr First = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::And);
		Driver.AddFilter(First, EFilterField::StartTime, EFilterOperator::Gt, FormatSeconds(Pick.StartAfter));
		Driver.AddFilter(First, EFilterField::TrackName, EFilterOperator::Eq, GameThread);
		FFilterConfiguratorNodePtr Second = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::And);
		Driver.AddFilter(Second, EFilterField::TimerName, EFilterOperator::Eq, TEXT("LoadModule"));
		Driver.AddFilter(Second, EFilterField::Duration, EFilterOperator::Gt, FormatSeconds(Pick.LongerThan));

		TestNavigation(*this, Driver, SelectEvents(Fixture.Events, [&IsLoadModuleOnGameThread, &Pick](const FCpuEvent& Event)
			{
				return IsLoadModuleOnGameThread(Event) && Event.StartTime > Pick.StartAfter && Event.GetDuration() > Pick.LongerThan;
			}));
		return;
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickFindNavigationAnyOfTwoGroups, TestNames::GetTimingInsightsName() + TEXT("QuickFind.Navigation.AnyOfTwoGroups"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FQuickFindNavigationAnyOfTwoGroups::RunTest(const FString& Parameters)
{
	RunWithFixture(*this, [this]()
	{
		FFixture Fixture;
		if (!Fixture.Init(*this))
		{
			return;
		}

		const FString TrackA = Fixture.GameThreadTrack;
		const FString TrackB = Fixture.SecondTrack;
		const double StartA = GetMedianStart(Fixture, TrackA);
		const double StartB = GetMedianStart(Fixture, TrackB);
		AddInfo(FString::Printf(TEXT("Chosen values: (Track Is %s and Start Time > %s s) or (Track Is %s and Start Time > %s s)"),
			*TrackA, *FormatSeconds(StartA), *TrackB, *FormatSeconds(StartB)));

		FQuickFindDriver Driver(*Fixture.TimingView);
		if (!Driver.Open(*this))
		{
			return;
		}
		Driver.ResetTree(EFilterGroupOperator::Or);
		FFilterConfiguratorNodePtr First = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::And);
		Driver.AddFilter(First, EFilterField::TrackName, EFilterOperator::Eq, TrackA);
		Driver.AddFilter(First, EFilterField::StartTime, EFilterOperator::Gt, FormatSeconds(StartA));
		FFilterConfiguratorNodePtr Second = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::And);
		Driver.AddFilter(Second, EFilterField::TrackName, EFilterOperator::Eq, TrackB);
		Driver.AddFilter(Second, EFilterField::StartTime, EFilterOperator::Gt, FormatSeconds(StartB));

		TestNavigation(*this, Driver, SelectEvents(Fixture.Events, [&TrackA, &TrackB, StartA, StartB](const FCpuEvent& Event)
			{
				return (Event.TrackName == TrackA && Event.StartTime > StartA) || (Event.TrackName == TrackB && Event.StartTime > StartB);
			}));
		return;
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickFindNavigationAllOfTwoNodesAnyOfTracks, TestNames::GetTimingInsightsName() + TEXT("QuickFind.Navigation.AllOfTwoNodesAnyOfTracks"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FQuickFindNavigationAllOfTwoNodesAnyOfTracks::RunTest(const FString& Parameters)
{
	RunWithFixture(*this, [this]()
	{
		FFixture Fixture;
		if (!Fixture.Init(*this))
		{
			return;
		}

		const FString TrackA = Fixture.GameThreadTrack;
		const FString TrackB = Fixture.SecondTrack;
		const FEventPredicate IsOnTracks = [&TrackA, &TrackB](const FCpuEvent& Event)
		{
			return Event.TrackName == TrackA || Event.TrackName == TrackB;
		};
		FStartAndDuration Pick;
		if (!PickStartAndDuration(*this, Fixture, IsOnTracks, 3, Pick))
		{
			return;
		}
		const FEventPredicate Expected = [&IsOnTracks, &Pick](const FCpuEvent& Event)
		{
			return IsOnTracks(Event) && Event.StartTime > Pick.StartAfter && Event.GetDuration() > Pick.LongerThan;
		};
		if (CountEvents(Fixture.Events, [&Pick, &IsOnTracks](const FCpuEvent& Event) { return !IsOnTracks(Event) && Event.StartTime > Pick.StartAfter && Event.GetDuration() > Pick.LongerThan; }) == 0)
		{
			AddInfo(TEXT("The track group excludes no event in this fixture: it is set but not proven to filter"));
		}

		FQuickFindDriver Driver(*Fixture.TimingView);
		if (!Driver.Open(*this))
		{
			return;
		}
		Driver.AddFilter(Driver.GetRoot(), EFilterField::Duration, EFilterOperator::Gt, FormatSeconds(Pick.LongerThan));
		Driver.AddFilter(Driver.GetRoot(), EFilterField::StartTime, EFilterOperator::Gt, FormatSeconds(Pick.StartAfter));
		FFilterConfiguratorNodePtr Tracks = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::Or);
		Driver.AddFilter(Tracks, EFilterField::TrackName, EFilterOperator::Eq, TrackA);
		Driver.AddFilter(Tracks, EFilterField::TrackName, EFilterOperator::Eq, TrackB);

		TestApplyFilter(*this, TEXT("Filter is applied"), Driver, Fixture.Events, Expected);
		TestNavigation(*this, Driver, SelectEvents(Fixture.Events, Expected));
		return;
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickFindNavigationAnyOfTwoAnyOfGroups, TestNames::GetTimingInsightsName() + TEXT("QuickFind.Navigation.AnyOfTwoAnyOfGroups"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FQuickFindNavigationAnyOfTwoAnyOfGroups::RunTest(const FString& Parameters)
{
	RunWithFixture(*this, [this]()
	{
		FFixture Fixture;
		if (!Fixture.Init(*this))
		{
			return;
		}

		const FString TrackB = Fixture.SecondTrack;
		const FString TrackC = Fixture.ThirdTrack;
		// Narrow window, so events on other tracks are excluded.
		const double StartAfter = GetPercentileThreshold(Fixture.GetValues([](const FCpuEvent&) { return true; }, [](const FCpuEvent& Event) { return Event.StartTime; }), 0.9);
		const double EndBefore = GetPercentileThreshold(Fixture.GetValues([](const FCpuEvent&) { return true; }, [](const FCpuEvent& Event) { return Event.EndTime; }), 0.1);
		AddInfo(FString::Printf(TEXT("Chosen values: Track Is %s, Start Time > %s s, Track Is %s, End Time < %s s"),
			*TrackB, *FormatSeconds(StartAfter), *TrackC, *FormatSeconds(EndBefore)));

		FQuickFindDriver Driver(*Fixture.TimingView);
		if (!Driver.Open(*this))
		{
			return;
		}
		Driver.ResetTree(EFilterGroupOperator::Or);
		FFilterConfiguratorNodePtr First = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::Or);
		Driver.AddFilter(First, EFilterField::TrackName, EFilterOperator::Eq, TrackB);
		Driver.AddFilter(First, EFilterField::StartTime, EFilterOperator::Gt, FormatSeconds(StartAfter));
		FFilterConfiguratorNodePtr Second = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::Or);
		Driver.AddFilter(Second, EFilterField::TrackName, EFilterOperator::Eq, TrackC);
		Driver.AddFilter(Second, EFilterField::EndTime, EFilterOperator::Lt, FormatSeconds(EndBefore));

		TestNavigation(*this, Driver, SelectEvents(Fixture.Events, [&TrackB, &TrackC, StartAfter, EndBefore](const FCpuEvent& Event)
			{
				return Event.TrackName == TrackB || Event.StartTime > StartAfter || Event.TrackName == TrackC || Event.EndTime < EndBefore;
			}));
		return;
	});
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickFindFilterAllOfTwoGroups, TestNames::GetTimingInsightsName() + TEXT("QuickFind.Filter.AllOfTwoGroups"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FQuickFindFilterAllOfTwoGroups::RunTest(const FString& Parameters)
{
	RunWithFixture(*this, [this]()
	{
		FFixture Fixture;
		if (!Fixture.Init(*this))
		{
			return;
		}

		const FString GameThread = Fixture.GameThreadTrack;
		const FEventPredicate IsLoadModuleOnGameThread = [GameThread](const FCpuEvent& Event)
		{
			return Event.TrackName == GameThread && Event.TimerName == TEXT("LoadModule");
		};
		FStartAndDuration Pick;
		if (!PickStartAndDuration(*this, Fixture, IsLoadModuleOnGameThread, 1, Pick))
		{
			return;
		}

		FQuickFindDriver Driver(*Fixture.TimingView);
		if (!Driver.Open(*this))
		{
			return;
		}
		FFilterConfiguratorNodePtr First = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::And);
		Driver.AddFilter(First, EFilterField::StartTime, EFilterOperator::Gt, FormatSeconds(Pick.StartAfter));
		Driver.AddFilter(First, EFilterField::TrackName, EFilterOperator::Eq, GameThread);
		FFilterConfiguratorNodePtr Second = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::And);
		Driver.AddFilter(Second, EFilterField::TimerName, EFilterOperator::Eq, TEXT("LoadModule"));
		Driver.AddFilter(Second, EFilterField::Duration, EFilterOperator::Gt, FormatSeconds(Pick.LongerThan));

		TestApplyFilter(*this, TEXT("All Of two groups"), Driver, Fixture.Events, [&IsLoadModuleOnGameThread, &Pick](const FCpuEvent& Event)
			{
				return IsLoadModuleOnGameThread(Event) && Event.StartTime > Pick.StartAfter && Event.GetDuration() > Pick.LongerThan;
			});
		return;
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickFindFilterAnyOfTwoAnyOfGroups, TestNames::GetTimingInsightsName() + TEXT("QuickFind.Filter.AnyOfTwoAnyOfGroups"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FQuickFindFilterAnyOfTwoAnyOfGroups::RunTest(const FString& Parameters)
{
	RunWithFixture(*this, [this]()
	{
		FFixture Fixture;
		if (!Fixture.Init(*this))
		{
			return;
		}

		const FString TrackB = Fixture.SecondTrack;
		const FString TrackC = Fixture.ThirdTrack;
		// Narrow window, so events on other tracks are excluded.
		const double StartAfter = GetPercentileThreshold(Fixture.GetValues([](const FCpuEvent&) { return true; }, [](const FCpuEvent& Event) { return Event.StartTime; }), 0.9);
		const double EndBefore = GetPercentileThreshold(Fixture.GetValues([](const FCpuEvent&) { return true; }, [](const FCpuEvent& Event) { return Event.EndTime; }), 0.1);
		AddInfo(FString::Printf(TEXT("Chosen values: Track Is %s, Start Time > %s s, Track Is %s, End Time < %s s"),
			*TrackB, *FormatSeconds(StartAfter), *TrackC, *FormatSeconds(EndBefore)));

		FQuickFindDriver Driver(*Fixture.TimingView);
		if (!Driver.Open(*this))
		{
			return;
		}
		Driver.ResetTree(EFilterGroupOperator::Or);
		FFilterConfiguratorNodePtr First = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::Or);
		Driver.AddFilter(First, EFilterField::TrackName, EFilterOperator::Eq, TrackB);
		Driver.AddFilter(First, EFilterField::StartTime, EFilterOperator::Gt, FormatSeconds(StartAfter));
		FFilterConfiguratorNodePtr Second = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::Or);
		Driver.AddFilter(Second, EFilterField::TrackName, EFilterOperator::Eq, TrackC);
		Driver.AddFilter(Second, EFilterField::EndTime, EFilterOperator::Lt, FormatSeconds(EndBefore));

		TestApplyFilter(*this, TEXT("Any Of two Any Of groups"), Driver, Fixture.Events, [&TrackB, &TrackC, StartAfter, EndBefore](const FCpuEvent& Event)
			{
				return Event.TrackName == TrackB || Event.StartTime > StartAfter || Event.TrackName == TrackC || Event.EndTime < EndBefore;
			});
		return;
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickFindFilterOneFilterNode, TestNames::GetTimingInsightsName() + TEXT("QuickFind.Filter.OneFilterNode"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FQuickFindFilterOneFilterNode::RunTest(const FString& Parameters)
{
	RunWithFixture(*this, [this]()
	{
		FFixture Fixture;
		if (!Fixture.Init(*this))
		{
			return;
		}
		FQuickFindDriver Driver(*Fixture.TimingView);
		if (!Driver.Open(*this))
		{
			return;
		}

		TestTrue(TEXT("The Quick Find tab is open"), FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FName(TEXT("InsightsQuickFind_") + Fixture.TimingView->GetName().ToString()))).IsValid());

		auto RunStep = [this, &Driver, &Fixture](const FString& What, EFilterField Field, EFilterOperator Operator, const FString& Value, const FEventPredicate& Expected)
		{
			Driver.ClearFilters();
			Driver.ResetTree(EFilterGroupOperator::And);
			Driver.AddFilter(Driver.GetRoot(), Field, Operator, Value);
			AddInfo(FString::Printf(TEXT("%s: value '%s'"), *What, *Value));
			TestApplyFilter(*this, What, Driver, Fixture.Events, Expected);
		};

		const double StartAfter = GetMedianStart(Fixture, Fixture.GameThreadTrack);
		RunStep(TEXT("Start Time >"), EFilterField::StartTime, EFilterOperator::Gt, FormatSeconds(StartAfter),
			[StartAfter](const FCpuEvent& Event) { return Event.StartTime > StartAfter; });

		const double EndBefore = GetMedianEnd(Fixture);
		RunStep(TEXT("End Time <"), EFilterField::EndTime, EFilterOperator::Lt, FormatSeconds(EndBefore),
			[EndBefore](const FCpuEvent& Event) { return Event.EndTime < EndBefore; });

		// Rounded down so the longest event is kept.
		const TArray<double> LoadModuleDurations = Fixture.GetValues([](const FCpuEvent& Event) { return Event.TimerName == TEXT("LoadModule"); },
			[](const FCpuEvent& Event) { return Event.GetDuration(); });
		const double AtLeast = FMath::FloorToDouble(FMath::Max(LoadModuleDurations) * 1.e9) * 1.e-9;
		RunStep(TEXT("Duration >="), EFilterField::Duration, EFilterOperator::Gte, FormatSeconds(AtLeast),
			[AtLeast](const FCpuEvent& Event) { return Event.GetDuration() >= AtLeast; });

		const FString GameThread = Fixture.GameThreadTrack;
		RunStep(TEXT("Track Is"), EFilterField::TrackName, EFilterOperator::Eq, GameThread,
			[GameThread](const FCpuEvent& Event) { return Event.TrackName == GameThread; });

		// Stands in for FEngineLoop, which tool traces lack.
		TMap<FString, int32> GameThreadTimers;
		for (const FCpuEvent& Event : Fixture.Events)
		{
			if (Event.TrackName == GameThread && Event.TimerName != TEXT("LoadModule"))
			{
				++GameThreadTimers.FindOrAdd(Event.TimerName);
			}
		}
		GameThreadTimers.ValueSort([](int32 A, int32 B) { return A > B; });
		const FString TimerName = GameThreadTimers.Num() > 0 ? GameThreadTimers.CreateConstIterator().Key() : FString();
		if (TestFalse(TEXT("The GameThread track has a timer other than LoadModule"), TimerName.IsEmpty()))
		{
			RunStep(TEXT("TimerName Is"), EFilterField::TimerName, EFilterOperator::Eq, TimerName,
				[&TimerName](const FCpuEvent& Event) { return Event.TimerName.Equals(TimerName, ESearchCase::IgnoreCase); });
		}

		const FString Part = TEXT("Parallel");
		if (TestTrue(TEXT("The trace has timers whose name contains 'Parallel'"), Fixture.Events.ContainsByPredicate([&Part](const FCpuEvent& Event) { return Event.TimerName.Contains(Part); })))
		{
			RunStep(TEXT("TimerName Contains"), EFilterField::TimerName, EFilterOperator::Contains, Part,
				[&Part](const FCpuEvent& Event) { return Event.TimerName.Contains(Part); });
		}

		const uint32 TimerId = Fixture.LoadModuleTimerId;
		RunStep(TEXT("Timer Id ="), EFilterField::TimerId, EFilterOperator::Eq, FString::FromInt(TimerId),
			[TimerId](const FCpuEvent& Event) { return Event.TimerId == TimerId; });

		return;
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickFindFilterTwoFilterNodes, TestNames::GetTimingInsightsName() + TEXT("QuickFind.Filter.TwoFilterNodes"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FQuickFindFilterTwoFilterNodes::RunTest(const FString& Parameters)
{
	RunWithFixture(*this, [this]()
	{
		FFixture Fixture;
		if (!Fixture.Init(*this))
		{
			return;
		}
		FQuickFindDriver Driver(*Fixture.TimingView);
		if (!Driver.Open(*this))
		{
			return;
		}

		const uint32 LoadModuleId = Fixture.LoadModuleTimerId;
		const FString GameThread = Fixture.GameThreadTrack;
		const FString TrackB = Fixture.SecondTrack;

		const TArray<double> LoadModuleDurations = GetMidpoints(Fixture.GetValues([LoadModuleId](const FCpuEvent& Event) { return Event.TimerId == LoadModuleId; },
			[](const FCpuEvent& Event) { return Event.GetDuration(); }));
		if (TestTrue(TEXT("LoadModule events have different durations"), LoadModuleDurations.Num() > 0))
		{
			const double AtLeast = LoadModuleDurations[LoadModuleDurations.Num() / 2];
			Driver.ResetTree(EFilterGroupOperator::And);
			Driver.AddFilter(Driver.GetRoot(), EFilterField::TimerId, EFilterOperator::Eq, FString::FromInt(LoadModuleId));
			Driver.AddFilter(Driver.GetRoot(), EFilterField::Duration, EFilterOperator::Gte, FormatSeconds(AtLeast));
			TestApplyFilter(*this, TEXT("All Of Timer Id and Duration"), Driver, Fixture.Events, [LoadModuleId, AtLeast](const FCpuEvent& Event)
				{
					return Event.TimerId == LoadModuleId && Event.GetDuration() >= AtLeast;
				});
		}

		Driver.ClearFilters();
		Driver.ResetTree(EFilterGroupOperator::Or);
		Driver.AddFilter(Driver.GetRoot(), EFilterField::TimerId, EFilterOperator::Eq, FString::FromInt(LoadModuleId));
		Driver.AddFilter(Driver.GetRoot(), EFilterField::TrackName, EFilterOperator::Contains, TrackB);
		TestApplyFilter(*this, TEXT("Any Of Timer Id and Track Contains"), Driver, Fixture.Events, [LoadModuleId, &TrackB](const FCpuEvent& Event)
			{
				return Event.TimerId == LoadModuleId || Event.TrackName.Contains(TrackB);
			});

		// New groups start as All Of with no children.
		Driver.ClearFilters();
		Driver.ResetTree(EFilterGroupOperator::And);
		FFilterConfiguratorNodePtr NewGroup = MakeShared<FFilterConfiguratorNode>(true);
		TestTrue(TEXT("A new group uses All Of"), NewGroup->GetSelectedFilterGroupOperator().IsValid() && NewGroup->GetSelectedFilterGroupOperator()->GetType() == EFilterGroupOperator::And);
		TestEqual(TEXT("A new group has no filter nodes"), NewGroup->GetChildrenCount(), 0);

		const double StartA = GetMedianStart(Fixture, GameThread);
		const double StartB = GetMedianStart(Fixture, TrackB);
		Driver.ResetTree(EFilterGroupOperator::Or);
		FFilterConfiguratorNodePtr First = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::And);
		Driver.AddFilter(First, EFilterField::TrackName, EFilterOperator::Eq, GameThread);
		Driver.AddFilter(First, EFilterField::StartTime, EFilterOperator::Gt, FormatSeconds(StartA));
		FFilterConfiguratorNodePtr Second = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::And);
		Driver.AddFilter(Second, EFilterField::TrackName, EFilterOperator::Eq, TrackB);
		Driver.AddFilter(Second, EFilterField::StartTime, EFilterOperator::Gt, FormatSeconds(StartB));
		TestEqual(TEXT("The root has two groups"), Driver.GetRoot()->GetChildrenCount(), 2);
		TestApplyFilter(*this, TEXT("Any Of two All Of groups"), Driver, Fixture.Events, [&GameThread, &TrackB, StartA, StartB](const FCpuEvent& Event)
			{
				return (Event.TrackName == GameThread && Event.StartTime > StartA) || (Event.TrackName == TrackB && Event.StartTime > StartB);
			});

		const FEventPredicate IsOnTracks = [&GameThread, &TrackB](const FCpuEvent& Event)
		{
			return Event.TrackName == GameThread || Event.TrackName == TrackB;
		};
		FStartAndDuration Pick;
		if (PickStartAndDuration(*this, Fixture, IsOnTracks, 1, Pick))
		{
			Driver.ClearFilters();
			Driver.ResetTree(EFilterGroupOperator::And);
			Driver.AddFilter(Driver.GetRoot(), EFilterField::Duration, EFilterOperator::Gt, FormatSeconds(Pick.LongerThan));
			Driver.AddFilter(Driver.GetRoot(), EFilterField::StartTime, EFilterOperator::Gt, FormatSeconds(Pick.StartAfter));
			FFilterConfiguratorNodePtr Tracks = Driver.AddGroup(Driver.GetRoot(), EFilterGroupOperator::Or);
			Driver.AddFilter(Tracks, EFilterField::TrackName, EFilterOperator::Eq, GameThread);
			Driver.AddFilter(Tracks, EFilterField::TrackName, EFilterOperator::Eq, TrackB);
			TestApplyFilter(*this, TEXT("All Of two nodes and Any Of tracks"), Driver, Fixture.Events, [&IsOnTracks, &Pick](const FCpuEvent& Event)
				{
					return IsOnTracks(Event) && Event.StartTime > Pick.StartAfter && Event.GetDuration() > Pick.LongerThan;
				});
		}

		return;
	});
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickFindWidgetKeyboardShortcut, TestNames::GetTimingInsightsName() + TEXT("QuickFind.Widget.KeyboardShortcut"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FQuickFindWidgetKeyboardShortcut::RunTest(const FString& Parameters)
{
	TSharedPtr<STimingView> TimingView = GetTimingView();
	if (!TestTrue(TEXT("The Timing view exists"), TimingView.IsValid()))
	{
		return false;
	}

	const FTabId QuickFindTab(FName(TEXT("InsightsQuickFind_") + TimingView->GetName().ToString()));
	TimingView->CloseQuickFindTab();
	TestFalse(TEXT("The Quick Find tab is closed before the shortcut"), FGlobalTabmanager::Get()->FindExistingLiveTab(QuickFindTab).IsValid());

	const FModifierKeysState Control(false, false, true, false, false, false, false, false, false);
	const FKeyEvent ControlF(EKeys::F, Control, 0, false, 0, 0);
	TestTrue(TEXT("The Timing view handles Ctrl+F"), TimingView->GetCommandList()->ProcessCommandBindings(ControlF));
	TestTrue(TEXT("Ctrl+F opens the Quick Find tab"), FGlobalTabmanager::Get()->FindExistingLiveTab(QuickFindTab).IsValid());

	TimingView->CloseQuickFindTab();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickFindWidgetSuggestions, TestNames::GetTimingInsightsName() + TEXT("QuickFind.Widget.Suggestions"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FQuickFindWidgetSuggestions::RunTest(const FString& Parameters)
{
	RunWithFixture(*this, [this]()
	{
		FFixture Fixture;
		if (!Fixture.Init(*this))
		{
			return;
		}
		FQuickFindDriver Driver(*Fixture.TimingView);
		if (!Driver.Open(*this))
		{
			return;
		}

		auto GetSuggestions = [&Driver](EFilterField Field, const FString& Text)
		{
			TArray<FString> Suggestions;
			for (const TSharedPtr<FFilter>& Filter : *Driver.GetRoot()->GetAvailableFilters())
			{
				if (Filter.IsValid() && Filter->GetKey() == static_cast<int32>(Field) && Filter->Is<FFilterWithSuggestions>())
				{
					Filter->As<FFilterWithSuggestions>().GetSuggestions(Text, Suggestions);
				}
			}
			return Suggestions;
		};

		const TArray<FString> TrackSuggestions = GetSuggestions(EFilterField::TrackName, TEXT("G"));
		TestTrue(TEXT("Track suggestions for 'G' are offered"), TrackSuggestions.Num() > 0);
		TestTrue(TEXT("Every track suggestion for 'G' contains 'G'"), !TrackSuggestions.ContainsByPredicate([](const FString& Suggestion) { return !Suggestion.Contains(TEXT("G")); }));
		TestTrue(TEXT("Track suggestions for 'G' include the GameThread track"), TrackSuggestions.Contains(Fixture.GameThreadTrack));

		// 'fen' matches FEngineLoop when the trace has it.
		const bool bHasFen = Fixture.Events.ContainsByPredicate([](const FCpuEvent& Event) { return Event.TimerName.Contains(TEXT("fen")); });
		const FString Part = bHasFen ? FString(TEXT("fen")) : FString(TEXT("oadMod"));
		AddInfo(FString::Printf(TEXT("Timer name text: '%s'"), *Part));
		const TArray<FString> TimerSuggestions = GetSuggestions(EFilterField::TimerName, Part);
		TestTrue(TEXT("Timer name suggestions are offered"), TimerSuggestions.Num() > 0);
		TestTrue(TEXT("Every timer name suggestion contains the typed text"), !TimerSuggestions.ContainsByPredicate([&Part](const FString& Suggestion) { return !Suggestion.Contains(Part); }));
		if (!bHasFen)
		{
			TestTrue(TEXT("Timer name suggestions include LoadModule"), TimerSuggestions.Contains(TEXT("LoadModule")));
		}

		Driver.AddFilter(Driver.GetRoot(), EFilterField::StartTime, EFilterOperator::Gt, FormatSeconds(GetMedianStart(Fixture, Fixture.GameThreadTrack)));
		Driver.ApplyFilter();
		TestTrue(TEXT("Apply Filter sets a filter on the Timing view"), Fixture.TimingView->GetFilterConfigurator().IsValid());
		Driver.ClearFilters();
		TestFalse(TEXT("Clear Filters removes the filter from the Timing view"), Fixture.TimingView->GetFilterConfigurator().IsValid());

		return;
	});
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::Automation::QuickFindTests

#endif // WITH_AUTOMATION_TESTS
