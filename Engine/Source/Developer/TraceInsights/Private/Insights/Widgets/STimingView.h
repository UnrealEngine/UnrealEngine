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

	/** Gets the name of the view. */
	virtual const FName& GetName() const override { return ViewName; }

	bool IsCompactModeEnabled() const;
	void ToggleCompactMode();

	bool IsAutoHideEmptyTracksEnabled() const;
	void ToggleAutoHideEmptyTracks();

	bool IsPanningOnScreenEdgesEnabled() const;
	void TogglePanningOnScreenEdges();

	bool IsSmoothZoomingEnabled() const;
	void ToggleSmoothZooming();

	bool QuickFind_CanExecute() const;
	void QuickFind_Execute();

	/** Gets the time ruler track. It includes the custom time markers (ones user can drag with mouse). */
	TSharedRef<FTimeRulerTrack> GetTimeRulerTrack() { return TimeRulerTrack; }
	const TSharedRef<const FTimeRulerTrack> GetTimeRulerTrack() const { return TimeRulerTrack; }

	/** Gets the default (custom) time marker (for backward compatibility). */
	TSharedRef<FTimeMarker> GetDefaultTimeMarker() { return DefaultTimeMarker; }
	const TSharedRef<const FTimeMarker> GetDefaultTimeMarker() const { return DefaultTimeMarker; }

	/** Resets internal widget's data to the default one. */
	void Reset(bool bIsFirstReset = false);

	/**
	 * Ticks this widget.  Override in derived classes, but always call the parent implementation.
	 *
	 * @param  AllottedGeometry The space allotted for this widget
	 * @param  InCurrentTime  Current absolute real time
	 * @param  InDeltaTime  Real time passed since last tick
	 */
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	/**
	 * The system calls this method to notify the widget that a mouse button was pressed within it. This event is bubbled.
	 *
	 * @param MyGeometry The Geometry of the widget receiving the event
	 * @param MouseEvent Information about the input event
	 *
	 * @return Whether the event was handled along with possible requests for the system to take action.
	 */
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/**
	 * The system calls this method to notify the widget that a mouse button was release within it. This event is bubbled.
	 *
	 * @param MyGeometry The Geometry of the widget receiving the event
	 * @param MouseEvent Information about the input event
	 *
	 * @return Whether the event was handled along with possible requests for the system to take action.
	 */
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/**
	 * Called when a mouse button is double clicked.  Override this in derived classes.
	 *
	 * @param  InMyGeometry  Widget geometry
	 * @param  InMouseEvent  Mouse button event
	 *
	 * @return  Returns whether the event was handled, along with other possible actions
	 */
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/**
	 * The system calls this method to notify the widget that a mouse moved within it. This event is bubbled.
	 *
	 * @param MyGeometry The Geometry of the widget receiving the event
	 * @param MouseEvent Information about the input event
	 *
	 * @return Whether the event was handled along with possible requests for the system to take action.
	 */
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/**
	 * The system will use this event to notify a widget that the cursor has entered it. This event is NOT bubbled.
	 *
	 * @param MyGeometry The Geometry of the widget receiving the event
	 * @param MouseEvent Information about the input event
	 */
	virtual void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/**
	 * The system will use this event to notify a widget that the cursor has left it. This event is NOT bubbled.
	 *
	 * @param MouseEvent Information about the input event
	 */
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;

	/**
	 * Called when the mouse wheel is spun. This event is bubbled.
	 *
	 * @param  MouseEvent  Mouse event
	 *
	 * @return  Returns whether the event was handled, along with other possible actions
	 */
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/**
	 * Called when the user is dropping something onto a widget; terminates drag and drop.
	 *
	 * @param MyGeometry      The geometry of the widget receiving the event.
	 * @param DragDropEvent   The drag and drop event.
	 *
	 * @return A reply that indicated whether this event was handled.
	 */
	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;

	/**
	 * Called during drag and drop when the drag enters a widget.
	 *
	 * Enter/Leave events in slate are meant as lightweight notifications.
	 * So we do not want to capture mouse or set focus in response to these.
	 * However, OnDragEnter must also support external APIs (e.g. OLE Drag/Drop)
	 * Those require that we let them know whether we can handle the content
	 * being dragged OnDragEnter.
	 *
	 * The concession is to return a can_handled/cannot_handle
	 * boolean rather than a full FReply.
	 *
	 * @param MyGeometry      The geometry of the widget receiving the event.
	 * @param DragDropEvent   The drag and drop event.
	 *
	 * @return A reply that indicated whether the contents of the DragDropEvent can potentially be processed by this widget.
	 */
	virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;

	/**
	 * Called during drag and drop when the drag leaves a widget.
	 *
	 * @param DragDropEvent   The drag and drop event.
	 */
	virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override;

	/**
	 * Called during drag and drop when the mouse is being dragged over a widget.
	 *
	 * @param MyGeometry      The geometry of the widget receiving the event.
	 * @param DragDropEvent   The drag and drop event.
	 *
	 * @return A reply that indicated whether this event was handled.
	 */
	virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;

	/**
	 * Called when the system wants to know which cursor to display for this Widget.  This event is bubbled.
	 *
	 * @return  The cursor requested (can be None.)
	 */
	virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override;

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// ITimingViewSession interface

	virtual void AddTopDockedTrack(TSharedPtr<FBaseTimingTrack> Track) override { AddTrack(Track, ETimingTrackLocation::TopDocked); }
	virtual bool RemoveTopDockedTrack(TSharedPtr<FBaseTimingTrack> Track) override { return RemoveTrack(Track); }

	virtual void AddBottomDockedTrack(TSharedPtr<FBaseTimingTrack> Track) override { AddTrack(Track, ETimingTrackLocation::BottomDocked); }
	virtual bool RemoveBottomDockedTrack(TSharedPtr<FBaseTimingTrack> Track) override { return RemoveTrack(Track); }

	virtual void AddScrollableTrack(TSharedPtr<FBaseTimingTrack> Track) override { AddTrack(Track, ETimingTrackLocation::Scrollable); }
	virtual bool RemoveScrollableTrack(TSharedPtr<FBaseTimingTrack> Track) override { return RemoveTrack(Track); }
	virtual void InvalidateScrollableTracksOrder() override;

	virtual void AddForegroundTrack(TSharedPtr<FBaseTimingTrack> Track) override { AddTrack(Track, ETimingTrackLocation::Foreground); }
	virtual bool RemoveForegroundTrack(TSharedPtr<FBaseTimingTrack> Track) override { return RemoveTrack(Track); }

	virtual void AddTrack(TSharedPtr<FBaseTimingTrack> Track, ETimingTrackLocation Location) override;
	virtual bool RemoveTrack(TSharedPtr<FBaseTimingTrack> Track) override;

	virtual TSharedPtr<FBaseTimingTrack> FindTrack(uint64 InTrackId) override;
	virtual void EnumerateTracks(TFunctionRef<void(TSharedPtr<FBaseTimingTrack> Track)> Callback) override;

	virtual double GetTimeMarker() const override;
	virtual void SetTimeMarker(double InTimeMarker) override;
	virtual void SetAndCenterOnTimeMarker(double InTimeMarker) override;

	virtual Timing::FSelectionChangedDelegate& OnSelectionChanged() override { return OnSelectionChangedDelegate; }
	virtual Timing::FTimeMarkerChangedDelegate& OnTimeMarkerChanged() override { return OnTimeMarkerChangedDelegate; }
	virtual Timing::FCustomTimeMarkerChangedDelegate& OnCustomTimeMarkerChanged() override { return OnCustomTimeMarkerChangedDelegate; }
	virtual Timing::FHoveredTrackChangedDelegate& OnHoveredTrackChanged() override { return OnHoveredTrackChangedDelegate; }
	virtual Timing::FHoveredEventChangedDelegate& OnHoveredEventChanged() override { return OnHoveredEventChangedDelegate; }
	virtual Timing::FSelectedTrackChangedDelegate& OnSelectedTrackChanged() override { return OnSelectedTrackChangedDelegate; }
	virtual Timing::FSelectedEventChangedDelegate& OnSelectedEventChanged() override { return OnSelectedEventChangedDelegate; }
	virtual Timing::FTrackVisibilityChangedDelegate& OnTrackVisibilityChanged() override { return OnTrackVisibilityChangedDelegate; }
	virtual Timing::FTrackAddedDelegate& OnTrackAdded() override { return OnTrackAddedDelegate; }
	virtual Timing::FTrackRemovedDelegate& OnTrackRemoved() override { return OnTrackRemovedDelegate; }

	virtual void ResetSelectedEvent() override
	{
		if (SelectedEvent)
		{
			SelectedEvent.Reset();
			OnSelectedEventChanged();
		}
	}

	virtual void ResetEventFilter() override { SetEventFilter(nullptr); }

	virtual void PreventThrottling() override;
	virtual void AddOverlayWidget(const TSharedRef<SWidget>& InWidget) override;

	virtual const TArray<TUniquePtr<ITimingEventRelation>>& GetCurrentRelations() const override { return CurrentRelations; }
	virtual TArray<TUniquePtr<ITimingEventRelation>>& EditCurrentRelations() override { return CurrentRelations; }
	virtual void AddRelation(TUniquePtr<ITimingEventRelation>& Relation) override { CurrentRelations.Add(MoveTemp(Relation)); }
	virtual void ClearRelations() override;

	////////////////////////////////////////////////////////////////////////////////////////////////////

	// The callback should return 'true' to continue the enumeration.
	void EnumerateAllTracks(TFunctionRef<bool(const TSharedPtr<FBaseTimingTrack>&)> Callback);

	const TArray<TSharedPtr<FBaseTimingTrack>>& GetTrackList(ETimingTrackLocation TrackLocation) const
	{
		static const TArray<TSharedPtr<FBaseTimingTrack>> EmptyTrackList;
		switch (TrackLocation)
		{
			case ETimingTrackLocation::Scrollable:   return ScrollableTracks;
			case ETimingTrackLocation::TopDocked:    return TopDockedTracks;
			case ETimingTrackLocation::BottomDocked: return BottomDockedTracks;
			case ETimingTrackLocation::Foreground:   return ForegroundTracks;
			default:                                 return EmptyTrackList;
		}
	}

	static const TCHAR* GetLocationName(ETimingTrackLocation Location);

	void ChangeTrackLocation(TSharedRef<FBaseTimingTrack> Track, ETimingTrackLocation NewLocation);
	bool CanChangeTrackLocation(TSharedRef<FBaseTimingTrack> Track, ETimingTrackLocation NewLocation) const;
	bool CheckTrackLocation(TSharedRef<FBaseTimingTrack> Track, ETimingTrackLocation Location) const;

	void UpdateScrollableTracksOrder();

	/**
	 * Updates the view after the visibility of one or more tracks changed, and broadcasts OnTrackVisibilityChanged.
	 * Call it after changing track visibility.
	 */
	virtual void HandleTrackVisibilityChanged();

	////////////////////////////////////////////////////////////////////////////////////////////////////

	const FTimingTrackViewport& GetViewport() const { return Viewport; }

	const FVector2D& GetMousePosition() const { return MousePosition; }

	double GetSelectionStartTime() const { return SelectionStartTime; }
	double GetSelectionEndTime() const { return SelectionEndTime; }

	bool IsSelecting() const { return bIsSelecting; }

	bool IsTimeSelectedInclusive(double Time) const { return Time >= SelectionStartTime && Time <= SelectionEndTime; }

	void SetAutoScroll(bool bOnOff);
	void ApplyAutoScroll();

	void ScrollAtPosY(float ScrollPosY);
	void BringIntoViewY(float InTopY, float InBottomY);
	void BringScrollableTrackIntoView(const FBaseTimingTrack& Track);
	void BringScrollableTrackIntoViewDelayed(TSharedPtr<FBaseTimingTrack> Track, int32 LaneDepth = -1);
	void ScrollAtTime(double StartTime);
	void CenterOnTimeInterval(double IntervalStartTime, double IntervalDuration);
	void ZoomOnTimeInterval(double IntervalStartTime, double IntervalDuration);
	void BringIntoView(double StartTime, double EndTime);
	void SelectTimeInterval(double IntervalStartTime, double IntervalDuration);
	void SelectToTimeMarker(double InTimeMarker);

	const TSharedPtr<FBaseTimingTrack> GetHoveredTrack() const { return HoveredTrack; }
	const TSharedPtr<const ITimingEvent> GetHoveredEvent() const { return HoveredEvent; }

	const TSharedPtr<FBaseTimingTrack> GetSelectedTrack() const { return SelectedTrack; }
	const TSharedPtr<const ITimingEvent> GetSelectedEvent() const { return SelectedEvent; }

	void SelectTimingTrack(const TSharedPtr<FBaseTimingTrack> InTrack, bool bBringTrackIntoView);
	void SelectTimingEvent(const TSharedPtr<const ITimingEvent> InEvent, bool bBringEventIntoViewHorizontally, bool bBringEventIntoViewVertically = false);

	const TSharedPtr<ITimingEventFilter> GetEventFilter() const { return TimingEventFilter; }
	void SetEventFilter(const TSharedPtr<ITimingEventFilter> InEventFilter);

	bool IsFilterByEventType(const uint64 EventType) const;

	const TSharedPtr<FBaseTimingTrack> GetTrackAt(float InPosX, float InPosY) const;

	TSharedPtr<FUICommandList> GetCommandList() { return CommandList; }

	void CloseQuickFindTab();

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
	TSharedPtr<UE::Insights::FFilterConfigurator> GetFilterConfigurator() { return FilterConfigurator; }

	const TMap<uint64, TSharedPtr<FBaseTimingTrack>>& GetAllTracks() const { return AllTracks; }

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
	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(16.0f, 16.0f);
	}

	/** Creates the command list and maps the view's commands into it. Called once by Construct. */
	virtual void BindCommands();

	/**
	 * Ends the session for the extenders before the view is destroyed: clears the track lists, the selected event
	 * and the custom filter configurator, then calls OnEndSession on the extenders. Calling it again does nothing.
	 * The destructor calls it first, before it unregisters the shared states. Call it only from a destructor: the
	 * view cannot be reset after it.
	 */
	void ShutdownSession();

	TSharedRef<SWidget> MakeAutoScrollOptionsMenu();

	TSharedRef<SWidget> MakeAllTracksMenu();
	void CreateAllTracksMenu(FMenuBuilder& MenuBuilder);

	TSharedRef<SWidget> MakeCpuGpuTracksFilterMenu();

	TSharedRef<SWidget> MakeOtherTracksFilterMenu();
	bool ShowHideGraphTrack_IsChecked() const;
	void ShowHideGraphTrack_Execute();

	TSharedRef<SWidget> MakePluginTracksFilterMenu();

	TSharedRef<SWidget> MakeViewModeMenu();

	void ShowContextMenu(const FPointerEvent& MouseEvent);
	void CreateTrackLocationMenu(FMenuBuilder& MenuBuilder, TSharedRef<FBaseTimingTrack> Track);

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// Auto-Scroll

	void SetAutoScrollFrameAlignment(int32 FrameType);
	bool CompareAutoScrollFrameAlignment(int32 FrameType) const;

	void SetAutoScrollViewportOffset(double Percent);
	bool CompareAutoScrollViewportOffset(double Percent) const;

	void SetAutoScrollDelay(double Delay);
	bool CompareAutoScrollDelay(double Delay) const;

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// Auto-Zoom / Linear Interpolated ScaleX

	static double Interpolate(double Value, double Origin, double Target, double SpeedFactor, double Tolerance);
	void UpdateAutoZooming(double InDeltaTime);
	void CancelAutoZooming();

	////////////////////////////////////////////////////////////////////////////////////////////////////

	void UpdatePositionForScrollableTracks();

	double EnforceHorizontalScrollLimits(const double InStartTime);
	float EnforceVerticalScrollLimits(const float InScrollPosY);

	/**
	 * Called when the user scrolls the horizontal scrollbar.
	 *
	 * @param ScrollOffset Scroll offset as a fraction between 0 and 1.
	 */
	void HorizontalScrollBar_OnUserScrolled(float ScrollOffset);
	void UpdateHorizontalScrollBar();

	/**
	 * Called when the user scrolls the vertical scrollbar.
	 *
	 * @param ScrollOffset Scroll offset as a fraction between 0 and 1.
	 */
	void VerticalScrollBar_OnUserScrolled(float ScrollOffset);
	void UpdateVerticalScrollBar();

	////////////////////////////////////////////////////////////////////////////////////////////////////

	void RaiseSelectionChanging();
	void RaiseSelectionChanged();

	void RaiseTimeMarkerChanging(TSharedRef<FTimeMarker> InTimeMarker);
	void RaiseTimeMarkerChanged(TSharedRef<FTimeMarker> InTimeMarker);

	void UpdateHoveredTimingEvent(float InMousePosX, float InMousePosY);

	void OnSelectedTimingEventChanged();

	void SelectHoveredTimingTrack();
	void SelectHoveredTimingEvent();

	void SelectLeftTimingEvent();
	void SelectRightTimingEvent();
	void SelectUpTimingEvent();
	void SelectDownTimingEvent();

	void FrameSelection();

	// Get all the plugin extenders we care about
	TArray<UE::Insights::Timing::ITimingViewExtender*> GetExtenders() const;

	FReply AllowTracksToProcessOnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);
	FReply AllowTracksToProcessOnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);
	FReply AllowTracksToProcessOnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);

	void SetTrackPosY(FBaseTimingTrack& Track, float TrackPosY) const;

	void FindFirstEvent(bool bUseCustomFilter);
	void FindPrevEvent(bool bUseCustomFilter);
	void FindNextEvent(bool bUseCustomFilter);
	void FindLastEvent(bool bUseCustomFilter);
	void FindMaxEvent();
	void FindMinEvent();
	void PostFindEvent(TSharedPtr<const ITimingEvent> BestMatchEvent);
	TSharedPtr<const FBaseTimingTrack> FindPriorityTrack(FFilterConfiguratorNode& Node);
	void FilterAllTracks();
	void ClearFilters();

	TSharedRef<SDockTab> SpawnQuickFindTab(const FSpawnTabArgs& Args);
	bool CanSpawnQuickFindTab(const FSpawnTabArgs& Args) const;
	void PopulateTrackSuggestionList(const FString& Text, TArray<FString>& OutSuggestions);

	typedef TFunctionRef<void(TSharedPtr<const FBaseTimingTrack> Track)> EnumerateFilteredTracksCallback;
	void EnumerateFilteredTracks(TSharedPtr<UE::Insights::FFilterConfigurator> FilterConfigurator, TSharedPtr<const FBaseTimingTrack> PriorityTrack, EnumerateFilteredTracksCallback Callback);

	/** The FilterConfigurator needs to be updated so that custom filters work correctly when analysis is still running
	  * and the timer list can change.
	  */
	void UpdateFilters();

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

private:
	/** Gets the view's current values of the members of FSettings that ESetting names. */
	FSettings GetCurrentSettings() const;

protected:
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

private:
	/** True once ShutdownSession has run. It is never reset: only destruction follows. */
	bool bIsSessionShutDown = false;
};

} // namespace UE::Insights::TimingProfiler
