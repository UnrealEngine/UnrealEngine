// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Input/CursorReply.h"
#include "Input/Reply.h"
#include "Layout/Geometry.h"
#include "Templates/Function.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWidget.h"

// TraceInsightsCore
#include "InsightsCore/Common/FixedCircularBuffer.h"
#include "InsightsCore/Timing/ViewModels/BaseTimingTrack.h"
#include "InsightsCore/Timing/ViewModels/ITimingEvent.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewSession.h"
#include "InsightsCore/Timing/ViewModels/TimingTrackViewport.h"
#include "InsightsCore/Timing/ViewModels/TooltipDrawState.h"

class FExtender;
class FGraphTrack;
class FMenuBuilder;
class FSpawnTabArgs;
class FToolBarBuilder;
class FUICommandList;
class SDockTab;
class SOverlay;
class SScrollBar;
struct FSlateBrush;

namespace TraceServices
{
	class IAnalysisSession;
}

namespace UE::Insights::Timing
{
	class ITimingViewExtender;
}

namespace UE::Insights
{

class FFilter;
class FFilterConfigurator;
class FFilterConfiguratorNode;
class FQuickFind;
class FTimeMarker;
class FTimeRulerTrack;
class SQuickFind;

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * The base class of the timing view widget. It holds the generic state of a timing view: the viewport, the tracks,
 * the time ruler, the main graph track, the input, hover and selection state, auto-scroll, panning and zooming, the
 * delegates of ITimingViewSession, the command list and Quick Find.
 */
class SBaseTimingView : public SCompoundWidget, public Timing::ITimingViewSession
{
public:
	/** The persistent options of a timing view. The default values apply when no settings are loaded. */
	struct FSettings
	{
		/** The zoom level a session starts with, in seconds between two major tick marks of the time ruler. */
		double DefaultZoomLevel = 5.0;
		/** Whether empty tracks are hidden. */
		bool bAutoHideEmptyTracks = true;
		/** Whether panning continues while the mouse cursor is at an edge of the screen. */
		bool bAllowPanningOnScreenEdges = false;
		/** Whether zooming is animated. */
		bool bSmoothZooming = false;
		/** Whether the view follows the end of the session while the session is analyzed. */
		bool bAutoScroll = false;
		/** The frame type (ETraceFrameType) that auto-scroll aligns to, or -1 for no alignment. */
		int32 AutoScrollFrameAlignment = 0;
		/**
		 * The offset of the viewport while auto-scrolling, as a fraction of the viewport width (0.1 = 10%).
		 * Positive values leave empty space after the end of the session; negative values hide the end of the session.
		 */
		double AutoScrollViewportOffsetPercent = 0.1;
		/** The minimum time between two auto-scroll updates, in seconds. */
		double AutoScrollMinDelay = 0.3;
	};

	/** Identifies a member of FSettings that the view saves when it changes. DefaultZoomLevel is never saved. */
	enum class ESetting : uint8
	{
		AutoHideEmptyTracks,
		AllowPanningOnScreenEdges,
		SmoothZooming,
		AutoScroll,
		AutoScrollFrameAlignment,
		AutoScrollViewportOffsetPercent,
		AutoScrollMinDelay,
	};

	/** Default constructor. */
	SBaseTimingView();

	/** Virtual destructor. */
	virtual ~SBaseTimingView();

	SLATE_BEGIN_ARGS(SBaseTimingView)
		: _SimplifiedMode(false)
		{
			_Clipping = EWidgetClipping::ClipToBounds;
		}
		/**
		 * Hides the menus and extenders that are not allowed in simplified (UEFN) mode; see
		 * ITimingViewExtender::IsAllowedInSimplifiedMode. Read once, in Construct.
		 */
		SLATE_ARGUMENT(bool, SimplifiedMode)
	SLATE_END_ARGS()

	/**
	 * Construct this widget
	 *
	 * @param	InArgs	The declaration data for this widget
	 */
	void Construct(const FArguments& InArgs, FName InViewName);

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
	 * Updates the view after the visibility of one or more tracks changed: clears the hovered and selected track and
	 * event, broadcasting each change, hides the tooltip, then broadcasts OnTrackVisibilityChanged. Call it after
	 * changing track visibility. An override calls the base implementation first.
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

	TSharedPtr<UE::Insights::FFilterConfigurator> GetFilterConfigurator() { return FilterConfigurator; }

	const TMap<uint64, TSharedPtr<FBaseTimingTrack>>& GetAllTracks() const { return AllTracks; }

protected:
	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(16.0f, 16.0f);
	}

	/**
	 * Creates the command list and maps the view's commands into it. Called once by Construct. An override calls
	 * the base implementation first, which creates the list and registers FBaseTimingViewCommands, and then maps
	 * its own commands.
	 */
	virtual void BindCommands();

	/**
	 * Ends the session for the extenders before the view is destroyed: clears the track lists, the selected event
	 * and the custom filter configurator, then calls OnEndSession on the extenders. Calling it again does nothing.
	 * A derived class that registers per-view extenders calls it first in its destructor, before it unregisters
	 * them; the base destructor calls it too. Call it only from a destructor: the view must not be reset after it.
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

	/**
	 * Creates the main graph track. Called once by Construct, after the view name and simplified mode are set and
	 * before any extender is called. If it returns null, the view has no Show Main Graph Track command entry or
	 * binding. The view does not add the track: AddDefaultTracks adds it on each Reset. The default returns null.
	 */
	virtual TSharedPtr<FGraphTrack> CreateMainGraphTrack() { return nullptr; }

	/**
	 * Adds entries to the view's toolbars. Called once by Construct, after the extenders' ExtendMenuToolbars, so
	 * the entries come last. The default adds nothing.
	 */
	virtual void ExtendToolbars(FToolBarBuilder& LeftToolbar, FToolBarBuilder& RightToolbar) {}

	/**
	 * Adds the tracks every session of this view starts with, including the main graph track if the view has one.
	 * Called by Reset after the time ruler track is added, and before the extenders' OnBeginSession. It runs before
	 * the view applies the loaded auto-scroll, panning and smooth zoom settings and before it resets its input,
	 * selection and hover state; do not read that state here. The default adds nothing.
	 */
	virtual void AddDefaultTracks() {}

	/**
	 * Returns true if the view, after a Reset, looks for the first event of its visible tracks and scrolls to it
	 * when it starts late in the session. Called by Tick on each tick until that search ends; a false result or
	 * auto-scroll ends it. The default returns false.
	 */
	virtual bool ShouldAutoNavigateToFirstData() const { return false; }

	/**
	 * Adjusts a time interval that is about to become the selection, in place. Called by SelectTimeInterval.
	 * The default leaves it unchanged.
	 */
	virtual void SnapTimeInterval(double& StartTime, double& EndTime) const {}

	/**
	 * Gets the start time of the viewport for one auto-scroll update. DefaultStartTime puts the end of the session
	 * at the right edge of the viewport plus the auto-scroll offset. Return it unchanged for no alignment, or a time
	 * that aligns the viewport with a frame (see FSettings::AutoScrollFrameAlignment). The default returns it
	 * unchanged.
	 */
	virtual double AlignAutoScrollStartTime(double DefaultStartTime) const;

	/**
	 * Called when an event becomes the selected event, after its track has updated its stats and handled the
	 * selection, and before the view broadcasts OnSelectedEventChanged. Not called when the selection is cleared.
	 * The default does nothing.
	 */
	virtual void OnTimingEventSelected(const ITimingEvent& InEvent) {}

	/**
	 * Adds lines to the view's debug info box, after the view's first three lines and before its graph track line.
	 * Add at most GetExtraDebugInfoLineCount() lines. Called by OnPaint while IsDebugInfoEnabled() is true.
	 * The default adds nothing.
	 */
	virtual void GetExtraDebugInfoLines(TArray<FString>& OutLines) const {}

	/**
	 * Gets the number of lines that GetExtraDebugInfoLines() can add; the debug box keeps room for them.
	 * The default returns 0.
	 */
	virtual int32 GetExtraDebugInfoLineCount() const { return 0; }

	/**
	 * Called after a left click in the view has selected the hovered track and event. InEvent is the event under the
	 * mouse cursor, or null for a click on empty space. The default does nothing. If no event is selected when it
	 * returns, the view then clears the time selection.
	 */
	virtual void OnTimingEventClicked(const TSharedPtr<const ITimingEvent>& InEvent, const FPointerEvent& MouseEvent) {}

	/**
	 * Snaps the time of the time marker the user is dragging and returns the snapped time. Called by OnMouseMove
	 * while scrubbing. ScaleX is the horizontal scale of the viewport, in pixels per second. The default returns
	 * Time unchanged.
	 */
	virtual double SnapScrubbingTime(double Time, double ScaleX) const { return Time; }

	/**
	 * Adds sections to the View Mode menu, between its View Mode and Misc Settings sections. The default adds
	 * nothing.
	 */
	virtual void ExtendViewModeMenu(FMenuBuilder& MenuBuilder) {}

	/**
	 * Adds menu extensions for the view's context menu. Called each time the context menu opens, before it is
	 * built. Anchor entries on the extension hooks of the view's own entries: "QuickFind", "GoToTime" and the
	 * section "TimingViewMisc", whose After hook places entries after the view's last entry. Entries at "QuickFind"
	 * and "GoToTime" go inside the view's section, so do not begin a section there (FMenuBuilder::BeginSection
	 * checks that no section is open); to add a section, use the After hook of "TimingViewMisc". The extender
	 * applies to the whole menu, including the hovered track's entries and submenus. The default adds nothing.
	 */
	virtual void ExtendContextMenu(TSharedRef<FExtender> Extender) {}

	/**
	 * Adds filters to the Quick Find filter list, after the view's start time, end time, duration and track filters
	 * and before the filters of the extenders. Called once, when Quick Find opens for the first time. The default
	 * adds nothing.
	 */
	virtual void ExtendQuickFindFilters(FFilterConfigurator& InOutFilterConfigurator) {}

	/**
	 * Called by Find Previous, Next, Max and Min when no event is selected, for each node of the filter being searched
	 * that has a selected filter, depth first; the first non-null result is the track searched first. Null means the
	 * view has no priority track for this filter; the walk continues. The default returns null.
	 */
	virtual TSharedPtr<const FBaseTimingTrack> GetPriorityTrackForFilter(const FFilter& Filter) const { return nullptr; }

	/**
	 * Gets the analysis session the view shows, or null when there is none.
	 * The view reads the session duration and IsAnalysisComplete() from it and passes it to the extenders in Tick.
	 * Called at least once per tick; do not store the result across a Reset(). The default returns null.
	 */
	virtual TSharedPtr<const TraceServices::IAnalysisSession> GetAnalysisSession() const;

	/** Returns true if the view draws its debug info box over the tracks. The default returns false. */
	virtual bool IsDebugInfoEnabled() const;

	/**
	 * Gets the name of the message log listing that receives the view's notifications, such as "No event found!"
	 * from the Find commands. With NAME_None the view sends no notification. The default returns NAME_None.
	 */
	virtual FName GetLogListingName() const;

	/**
	 * Fills the settings a session of this view starts with. Called by Reset. OutSettings holds the default values
	 * on entry; leave a member unchanged to keep its default. The default leaves every member unchanged.
	 */
	virtual void LoadSettings(FSettings& OutSettings) const;

	/**
	 * Saves one setting after the user or a caller of a setter sets it. Save only the member named by Setting; the
	 * other members hold the view's current values, except DefaultZoomLevel, which is never saved and holds its
	 * default. The view calls this on every set, also when the value did not change (for example SetAutoScroll(false)
	 * on each tick while panning), so save only when the value differs from the stored one. The default saves
	 * nothing.
	 */
	virtual void SaveSetting(ESetting Setting, const FSettings& Settings);

private:
	/** Gets the view's current values of the members of FSettings that ESetting names. */
	FSettings GetCurrentSettings() const;

protected:
	////////////////////////////////////////////////////////////

	/** The name of the view. */
	FName ViewName;

	/** The track's viewport. Encapsulates info about position and scale. */
	FTimingTrackViewport Viewport;

	////////////////////////////////////////////////////////////

	/** All created tracks.
	  * Maps track id to track pointer.
	  */
	TMap<uint64, TSharedPtr<FBaseTimingTrack>> AllTracks;

	TArray<TSharedPtr<FBaseTimingTrack>> TopDockedTracks; /**< tracks docked on top, in the order to be displayed (top to bottom) */
	TArray<TSharedPtr<FBaseTimingTrack>> BottomDockedTracks; /**< tracks docked on bottom, in the order to be displayed (top to bottom) */
	TArray<TSharedPtr<FBaseTimingTrack>> ScrollableTracks; /**< tracks in scrollable area, in the order to be displayed (top to bottom) */
	TArray<TSharedPtr<FBaseTimingTrack>> ForegroundTracks; /**< tracks to draw over top/scrollable/bottom tracks (can use entire area), in the order to be displayed (back to front) */

	/** Whether the order of scrollable tracks is dirty and list need to be re-sorted */
	bool bScrollableTracksOrderIsDirty = false;

	////////////////////////////////////////////////////////////

	/** The time ruler track. It includes the custom time markers (ones user can drag with mouse). */
	TSharedRef<FTimeRulerTrack> TimeRulerTrack;

	/** The default time marker (for backward compatibility). */
	TSharedRef<FTimeMarker> DefaultTimeMarker;

	/** A graph track for frame times and CPU/GPU timing graphs. */
	TSharedPtr<FGraphTrack> GraphTrack;

	////////////////////////////////////////////////////////////

	/** The extension overlay containing external sub-widgets */
	TSharedPtr<SOverlay> ExtensionOverlay;

	/** Horizontal scroll bar, used for scrolling timing events' viewport. */
	TSharedPtr<SScrollBar> HorizontalScrollBar;

	/** Vertical scroll bar, used for scrolling timing events' viewport. */
	TSharedPtr<SScrollBar> VerticalScrollBar;

	////////////////////////////////////////////////////////////

	/** The current mouse position. */
	FVector2D MousePosition;

	/** Mouse position during the call on mouse button down. */
	FVector2D MousePositionOnButtonDown;
	double ViewportStartTimeOnButtonDown = 0.0;
	float ViewportScrollPosYOnButtonDown = 0.0f;

	/** Mouse position during the call on mouse button up. */
	FVector2D MousePositionOnButtonUp;

	float LastScrollPosY = 0.0f;

	bool bIsLMB_Pressed = false;
	bool bIsRMB_Pressed = false;

	bool bIsSpaceBarKeyPressed = false;
	bool bIsDragging = false;

	////////////////////////////////////////////////////////////
	// Auto-Scroll

	/** True if the viewport scrolls automatically. */
	bool bAutoScroll = false;

	/**
	 * Frame Alignment. Controls if auto-scroll should align center of the viewport with start of a frame or not.
	 * Valid options: -1 to disable frame alignment or the type of frame to align with (0 = Game or 1 = Rendering; see ETraceFrameType).
	 */
	int32 AutoScrollFrameAlignment = 0;

	/**
	 * Viewport offset while auto-scrolling, as percent of viewport width.
	 * If positive, it offsets the viewport forward, allowing an empty space at the right side of the viewport (i.e. after end of session).
	 * If negative, it offsets the viewport backward (i.e. end of session will be outside viewport).
	 */
	double AutoScrollViewportOffsetPercent = 0.0;

	/** Minimum time between two auto-scroll updates, in [seconds]. */
	double AutoScrollMinDelay = 0.0;

	/** Timestamp of last auto-scroll update, in [cycle64]. */
	uint64 LastAutoScrollTime = 0;

	////////////////////////////////////////////////////////////
	// Panning

	/** True, if the user is currently interactively panning the view (horizontally and/or vertically). */
	bool bIsPanning = false;

	/** If enabled, the panning is allowed to continue when mouse cursor reaches the edges of the screen. */
	bool bAllowPanningOnScreenEdges = false;

	float DPIScaleFactor = 1.0f;

	uint32 EdgeFrameCountX = 0;
	uint32 EdgeFrameCountY = 0;

	/** How to pan. */
	enum class EPanningMode : uint8
	{
		None = 0,
		Horizontal = 0x01,
		Vertical = 0x02,
		HorizontalAndVertical = Horizontal | Vertical,
	};
	EPanningMode PanningMode;

	float OverscrollLeft = 0.0f;
	float OverscrollRight = 0.0f;
	float OverscrollTop = 0.0f;
	float OverscrollBottom = 0.0f;

	////////////////////////////////////////////////////////////
	// Zooming

	bool bIsSmoothZoomingEnabled = true;
	bool bIsAutoZooming = false;
	double ZoomOriginScaleX = 0.0;
	double ZoomTargetScaleX = 0.0;
	float ZoomFixedX = 0.0f;

	////////////////////////////////////////////////////////////
	// Selection

	/** True, if the user is currently changing the selection. */
	bool bIsSelecting = false;

	double SelectionStartTime = 0.0;
	double SelectionEndTime = 0.0;

	TSharedPtr<FBaseTimingTrack> HoveredTrack;
	TSharedPtr<const ITimingEvent> HoveredEvent;

	TSharedPtr<FBaseTimingTrack> SelectedTrack;
	TSharedPtr<const ITimingEvent> SelectedEvent;

	TSharedPtr<FBaseTimingTrack> DelayedVisibleTrack;
	int32 DelayedVisibleTrackLaneDepth = -1;
	float DelayedVisibleTrackLastScrollHeight = 0.0f;
	int32 DelayedVisibleTrackCounter = 0;

	TSharedPtr<ITimingEventFilter> TimingEventFilter;

	FTooltipDrawState Tooltip;

	enum class ESelectionType
	{
		None,
		TimeRange,
		TimingEvent
	};
	ESelectionType LastSelectionType = ESelectionType::None;

	/** Throttle flag, allowing tracks to control whether Slate throttle should take place */
	bool bPreventThrottling = false;

	////////////////////////////////////////////////////////////
	// Misc

	const FSlateBrush* WhiteBrush = nullptr;
	const FSlateFontInfo MainFont;

	bool bDrawTopSeparatorLine = false;
	bool bDrawBottomSeparatorLine = false;

	bool bBringSelectedEventIntoViewVerticallyOnNextTick = false;

	// Debug stats
	typedef TFixedCircularBuffer<uint64, 32> FHistoryBuffer;
	FHistoryBuffer PreUpdateTracksDurationHistory;
	FHistoryBuffer UpdateTracksDurationHistory;
	FHistoryBuffer PostUpdateTracksDurationHistory;
	FHistoryBuffer TickDurationHistory;
	mutable FHistoryBuffer PreDrawTracksDurationHistory;
	mutable FHistoryBuffer DrawTracksDurationHistory;
	mutable FHistoryBuffer PostDrawTracksDurationHistory;
	mutable FHistoryBuffer TotalDrawDurationHistory;
	mutable FHistoryBuffer OnPaintDeltaTimeHistory;
	mutable uint64 LastOnPaintTime = 0;

	////////////////////////////////////////////////////////////
	// Delegates

	Timing::FSelectionChangedDelegate OnSelectionChangedDelegate;
	Timing::FTimeMarkerChangedDelegate OnTimeMarkerChangedDelegate;
	Timing::FCustomTimeMarkerChangedDelegate OnCustomTimeMarkerChangedDelegate;
	Timing::FHoveredTrackChangedDelegate OnHoveredTrackChangedDelegate;
	Timing::FHoveredEventChangedDelegate OnHoveredEventChangedDelegate;
	Timing::FSelectedTrackChangedDelegate OnSelectedTrackChangedDelegate;
	Timing::FSelectedEventChangedDelegate OnSelectedEventChangedDelegate;
	Timing::FTrackVisibilityChangedDelegate OnTrackVisibilityChangedDelegate;
	Timing::FTrackAddedDelegate OnTrackAddedDelegate;
	Timing::FTrackRemovedDelegate OnTrackRemovedDelegate;

	TSharedPtr<FUICommandList> CommandList;

	TArray<TUniquePtr<ITimingEventRelation>> CurrentRelations;

	TSharedPtr<FQuickFind> QuickFindVm;
	TSharedPtr<FFilterConfigurator> FilterConfigurator;
	// Temporary custom filter to run timer search queries from context menus.
	TSharedPtr<FFilterConfigurator> CustomFilterConfigurator;
	FName QuickFindTabId;
	bool bUpdateFilters = true;
	bool bIsSimplifiedMode = false;
	bool bAutoNavToFirstData = true;
	// While true, the one-time auto-navigation to the first data
	// holds its position and is NOT overridden by the elastic horizontal scroll-limit snapping.
	bool bKeepAutoNavPosition = false;
	double AutoNavTargetStartTime = 0.0;
	static constexpr double AutoNavPollingInterval = 0.5;
	double AutoNavAccumTime = AutoNavPollingInterval;

	// Used only between the creation of the widget and the spawning of the owning tab. When the tab is spawned, we relinquish ownership.
	TSharedPtr<SQuickFind> QuickFindWidgetSharedPtr;
	TWeakPtr<SQuickFind> QuickFindWidgetWeakPtr;

private:
	/** True once ShutdownSession has run. It is never reset: only destruction follows. */
	bool bIsSessionShutDown = false;
};

} // namespace UE::Insights
