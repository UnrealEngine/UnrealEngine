// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Widgets/SCompoundWidget.h"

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
class FToolBarBuilder;
class FUICommandList;
class SOverlay;
class SScrollBar;
struct FSlateBrush;

namespace TraceServices
{
	class IAnalysisSession;
}

namespace UE::Insights
{

class FFilter;
class FFilterConfigurator;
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

protected:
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
};

} // namespace UE::Insights
