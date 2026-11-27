// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Input/CursorReply.h"
#include "Input/Reply.h"
#include "Layout/Geometry.h"
#include "Styling/SlateTypes.h"
#include "Templates/Function.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWidget.h"

// TraceInsightsCore
#include "InsightsCore/Timing/ViewModels/BaseTimingTrack.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewSession.h"
#include "InsightsCore/Timing/ViewModels/TimingEvent.h"
#include "InsightsCore/Timing/ViewModels/TimingEventsTrack.h"
#include "InsightsCore/Timing/ViewModels/TimingTrackViewport.h"
#include "InsightsCore/Timing/ViewModels/TimingViewDrawHelper.h"

// TraceInsights
#include "Insights/TimingProfiler/ViewModels/TimerNode.h"
#include "Insights/Widgets/SBaseTimingView.h"

class FExtender;
class FGraphTrack;
class FMenuBuilder;
class FToolBarBuilder;
class FUICommandList;
class SDockTab;
class FSpawnTabArgs;

namespace TraceServices
{
	class IAnalysisSession;
}

namespace UE::Insights
{
	class FFilter;
	class FFilterConfigurator;
	enum class ETimingEventsColoringMode : uint32;
	class SLogView;
	class FFilterConfiguratorNode;
	class SPanelHelpButton;
	struct FPanelHelpContent;
	class FTimeRulerTrack;
	class FTimeMarker;
}

namespace UE::Insights::Timing
{
	class ITimingViewExtender;
}

class FTimingViewDrawHelper;

namespace UE::Insights::LoadingProfiler
{
	class FLoadingSharedState;
}

namespace UE::Insights::TimingProfiler
{

class FFrameSharedState;
class FThreadTimingSharedState;
class FTimingRegionsSharedState;
class FFileActivitySharedState;
class FUserAnnotationsTimingViewExtender;
enum class EVerseTimerNameDisplayMode : uint8;

class FMarkersTimingTrack;
class FTimingGraphTrack;

enum class ESelectEventType : uint32
{
	First,
	Previous,
	Next,
	Last,
	Min,
	Max
};

/** A custom widget used to display timing events. */
class STimingView : public SBaseTimingView
{
public:
	/** Default constructor. */
	STimingView();

	/** Virtual destructor. */
	virtual ~STimingView();

	SLATE_BEGIN_ARGS(STimingView)
		{
			_Clipping = EWidgetClipping::ClipToBounds;
		}
	SLATE_END_ARGS()

	/**
	 * Construct this widget
	 *
	 * @param	InArgs	The declaration data for this widget
	 */
	void Construct(const FArguments& InArgs, FName InViewName = NAME_None);

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

	virtual void HandleTrackVisibilityChanged() override;

	/** Sets the tab hosting this view; used by the panel help button to query tab well visibility. */
	void SetParentTab(const TWeakPtr<SDockTab>& InParentTab);

	/** The content of this panel's help button popover (as hosted by the Timing Profiler). */
	static FPanelHelpContent GetPanelHelpContent();

	bool GoToFrame_CanExecute() const;
	void GoToFrame_Execute();

	bool GoToTime_CanExecute() const;
	void GoToTime_Execute();

	bool TrimAndSaveAs_CanExecute() const;
	void TrimAndSaveAs_Execute();

	TSharedPtr<FFrameSharedState> GetFrameSharedState() const { return FrameSharedState; }
	TSharedPtr<FThreadTimingSharedState> GetThreadTimingSharedState() const { return ThreadTimingSharedState; }

	TSharedPtr<FFilterConfigurator> MakeCustomFilterConfigurator(uint32 TimerId, double IntervalStart, double IntervalEnd);

	void HideAllDefaultTracks();

	void CreateVerseTimerNameModeMenu(FMenuBuilder& MenuBuilder);

	void SnapToFrameBound(double& StartTime, double& EndTime) const;
	//bool AreTimeMarkersVisible() { return MarkersTrack->IsVisible(); }
	void SetTimeMarkersVisible(bool bOnOff);
	//bool IsDrawOnlyBookmarksEnabled() { return MarkersTrack->IsBookmarksTrack(); }
	void SetDrawOnlyBookmarks(bool bOnOff);

	TSharedPtr<FTimingGraphTrack> GetMainTimingGraphTrack();
	void ToggleGraphSeries(const TSharedPtr<const ITimingEvent> InEvent);

	void ToggleEventFilterByEventType(const uint64 EventType);

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// User Annotation shortcut handlers

private:
	// TODO: STimingView here reaches into a specific extender by type, and does so through
	// FTraceInsightsModule — both of which run against the ITimingViewExtender contract. When
	// STimingView is eventually split into a trace-agnostic base class (TraceInsightsCore) and a
	// TimingProfiler-specific derived class, annotations belong in the base as a generic feature.
	// The intended direction is to register the annotations extender as an IModularFeatures
	// implementation alongside other plugin extenders (see GetExtenders) and drive it through
	// generic ITimingViewExtender hooks or a dedicated interface, removing both the type-specific
	// access and the module dependency. The current direct access is scoped to these private
	// handlers and the TraceInsights module, so it can be migrated without touching external
	// callers.
	UE::Insights::TimingProfiler::FUserAnnotationsTimingViewExtender* FindAnnotationExtender() const;

	/** Cached extender pointer — avoids per-call FModuleManager::GetModulePtr (slow) from CanExecute predicates.
	 *  Safe because FTraceInsightsModule is process-lifetime: loaded once at IMPLEMENT_MODULE and never
	 *  unloaded in standalone UnrealInsights or the editor. The extender lives as a value member of the
	 *  module, so the address is stable for the widget's lifetime. If the module ever becomes unload/
	 *  reload-capable at runtime, this needs FModuleManager::OnModulesChanged invalidation. */
	mutable UE::Insights::TimingProfiler::FUserAnnotationsTimingViewExtender* CachedAnnotationExtender = nullptr;

public:
	void AddPointAnnotation_Execute();
	bool AddPointAnnotation_CanExecute() const;

	void AddRangeAnnotation_Execute();
	bool AddRangeAnnotation_CanExecute() const;

	void AddEventAnnotation_Execute();
	bool AddEventAnnotation_CanExecute() const;

	void ToggleAllAnnotationVisibility_Execute();
	bool ToggleAllAnnotationVisibility_IsChecked() const;

	void NextAnnotation_Execute();
	void PrevAnnotation_Execute();
	bool HasAnyAnnotations() const;

	void ToggleFloatingAnnotations_Execute();
	bool ToggleFloatingAnnotations_IsChecked() const;

	void SelectEventInstance(uint32 TimerId, ESelectEventType Type, bool bUseSelection);

	bool FindEventInstance_CanExecute() const;
	void FindEventInstance_Execute(ESelectEventType EventType);
	bool FindEventInstanceInSelection_CanExecute() const;
	void FindEventInstanceInSelection_Execute(ESelectEventType EventType);

protected:
	virtual void BindCommands() override;

	/** A non-null track must be an FTimingGraphTrack. */
	virtual TSharedPtr<FGraphTrack> CreateMainGraphTrack() override;
	virtual void ExtendToolbars(FToolBarBuilder& LeftToolbar, FToolBarBuilder& RightToolbar) override;
	virtual void AddDefaultTracks() override;
	virtual bool ShouldAutoNavigateToFirstData() const override;
	virtual void SnapTimeInterval(double& StartTime, double& EndTime) const override;
	virtual double AlignAutoScrollStartTime(double DefaultStartTime) const override;
	virtual void OnTimingEventSelected(const ITimingEvent& InEvent) override;
	virtual void GetExtraDebugInfoLines(TArray<FString>& OutLines) const override;
	virtual int32 GetExtraDebugInfoLineCount() const override;
	virtual void OnTimingEventClicked(const TSharedPtr<const ITimingEvent>& InEvent, const FPointerEvent& MouseEvent) override;
	virtual double SnapScrubbingTime(double Time, double ScaleX) const override;
	virtual void ExtendViewModeMenu(FMenuBuilder& MenuBuilder) override;
	virtual void ExtendContextMenu(TSharedRef<FExtender> Extender) override;
	virtual void ExtendQuickFindFilters(FFilterConfigurator& InOutFilterConfigurator) override;
	virtual TSharedPtr<const FBaseTimingTrack> GetPriorityTrackForFilter(const FFilter& Filter) const override;
	virtual TSharedPtr<const TraceServices::IAnalysisSession> GetAnalysisSession() const override;
	virtual bool IsDebugInfoEnabled() const override;
	virtual FName GetLogListingName() const override;
	virtual void LoadSettings(FSettings& OutSettings) const override;
	virtual void SaveSetting(ESetting Setting, const FSettings& Settings) override;

	void CreateDepthLimitMenu(FMenuBuilder& MenuBuilder);
	uint32 GetNextEventDepthLimitMax(uint32 InDepthLimitMax) const;
	void ChooseNextEventDepthLimitMax();
	void SetEventDepthLimitMax(uint32 InDepthLimitMax);

	void CreateCpuThreadTrackColoringModeMenu(FMenuBuilder& MenuBuilder);
	void SetCpuThreadTrackColoringMode(UE::Insights::ETimingEventsColoringMode Mode);
	bool CheckCpuThreadTrackColoringMode(UE::Insights::ETimingEventsColoringMode Mode);

	void SetVerseTimerNameDisplayMode(EVerseTimerNameDisplayMode Mode);
	bool CheckVerseTimerNameDisplayMode(EVerseTimerNameDisplayMode Mode);

	void AddGoToFrameMenuEntry(FMenuBuilder& MenuBuilder);
	void AddScrollLogViewMenuEntry(FMenuBuilder& MenuBuilder);
	void AddTrimAndSaveAsMenuEntry(FMenuBuilder& MenuBuilder);

	void PopulateRegionNameSuggestionList(const FString& Text, TArray<FString>& OutSuggestions);
	void PopulateRegionCategorySuggestionList(const FString& Text, TArray<FString>& OutSuggestions);
	ETraceFrameType GetFrameTypeToSnapTo() const;
	bool IsInTimingProfiler() const;
	TSharedPtr<SLogView> GetLogView() const;

	/** The help button shown in the toolbar while the tab well is hidden (Timing Profiler instance only). */
	TSharedPtr<SPanelHelpButton> FallbackHelpButton;

	////////////////////////////////////////////////////////////

	// Shared state for Frame Thread tracks
	TSharedPtr<FFrameSharedState> FrameSharedState;

	// Shared state for CPU/GPU Thread tracks
	TSharedPtr<FThreadTimingSharedState> ThreadTimingSharedState;

	// Shared state for Asset Loading tracks
	TSharedPtr<LoadingProfiler::FLoadingSharedState> LoadingSharedState;

	// Shared state for File Activity (I/O) tracks
	TSharedPtr<FFileActivitySharedState> FileActivitySharedState;

	// Shared state for Regions tracks
	TSharedPtr<FTimingRegionsSharedState> TimingRegionsSharedState;

	////////////////////////////////////////////////////////////

	/** The time markers track. It displays fixed time markers based on bookmarks and log messages. */
	TSharedRef<FMarkersTimingTrack> MarkersTrack;
};

} // namespace UE::Insights::TimingProfiler
