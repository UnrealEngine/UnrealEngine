// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

#define UE_API TRACEINSIGHTSCORE_API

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
class ITimingViewFeature;
class SQuickFind;

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * The base class of the timing view widget. It holds the generic state of a timing view: the viewport, the tracks,
 * the time ruler, the main graph track, the input, hover and selection state, auto-scroll, panning and zooming, the
 * delegates of ITimingViewSession, the command list, Quick Find and the Go To Time feature. A derived class adds its
 * own tracks, menu entries and commands through the protected hooks; a derived class or a host adds features with
 * AddFeature. A derived class provides the analysis session, the settings and the message log through the services
 * (virtual functions; GetAnalysisSession is public, the others are protected). A host can provide the services
 * instead through the delegates of FArguments: the default implementation of each service calls its delegate if it is
 * bound; without it, the view has no session, no debug info box and no message log, starts with the default settings,
 * saves nothing and does no frame alignment. An override of a service replaces the default implementation, so the
 * delegate is called only if the override calls the base implementation.
 *
 * Contracts for a host and a derived class:
 * - Call Reset(true) once after constructing the view, and Reset() when the session changes. Construct does not
 *   reset the view: until the first Reset, the view has no tracks, has not loaded its settings and has not called
 *   OnBeginSession on the extenders.
 * - Do not store the analysis session in the view; the view gets it from GetAnalysisSession() each time it needs it.
 * - A derived class sets _Clipping = EWidgetClipping::ClipToBounds in its own arguments, and passes SimplifiedMode to
 *   Construct.
 * - A derived class with per-view extenders registers them in its C++ constructor, so that Construct and the first
 *   Reset call them, and calls ShutdownSession in its destructor before it unregisters them.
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

	/**
	 * Identifies a member of FSettings that the view saves when it changes. Each value is the name of the member it
	 * identifies, without the b prefix of a bool member. DefaultZoomLevel is never saved.
	 */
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

	/** The persistent options of the Go To Time dialog. The default values apply when no options are loaded. */
	struct FGoToTimeSettings
	{
		/** The time the dialog shows, in seconds; negative for none. */
		double Time = -1.0;
		/** The duration of the time range that the view selects and zooms on, in seconds. */
		double TimeRangeDuration = 1.0;
		/** Whether the view zooms on the time range; else it centers on the time. */
		bool bZoomTimingView = true;
		/** Whether the view selects the time range. */
		bool bSelectTimeRange = true;
	};

	/** The delegate types of the service events of FArguments. */
	DECLARE_DELEGATE_RetVal(TSharedPtr<const TraceServices::IAnalysisSession>, FOnGetAnalysisSession);
	DECLARE_DELEGATE_RetVal(bool, FOnIsDebugInfoEnabled);
	DECLARE_DELEGATE_RetVal(FName, FOnGetLogListingName);
	DECLARE_DELEGATE_OneParam(FOnLoadSettings, FSettings& /*OutSettings*/);
	DECLARE_DELEGATE_TwoParams(FOnSaveSetting, ESetting /*Setting*/, const FSettings& /*Settings*/);
	DECLARE_DELEGATE_RetVal_FourParams(double, FOnAlignAutoScrollStartTime, const FTimingTrackViewport& /*Viewport*/, int32 /*FrameAlignment*/, double /*ViewportOffsetPercent*/, double /*DefaultStartTime*/);
	DECLARE_DELEGATE_OneParam(FOnLoadGoToTimeSettings, FGoToTimeSettings& /*OutSettings*/);
	DECLARE_DELEGATE_OneParam(FOnSaveGoToTimeSettings, const FGoToTimeSettings& /*Settings*/);

	/** Default constructor. */
	UE_API SBaseTimingView();

	/** Virtual destructor. */
	UE_API virtual ~SBaseTimingView();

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
		/**
		 * Gets the analysis session the view shows, or null when there is none. Called by the default
		 * GetAnalysisSession, at least once per tick. Pass a getter; do not capture the session. Without it the view
		 * has no session.
		 */
		SLATE_EVENT(FOnGetAnalysisSession, OnGetAnalysisSession)
		/**
		 * Returns true if the view draws its debug info box over the tracks. Called by the default IsDebugInfoEnabled,
		 * on each paint. Without it the view draws no debug info box.
		 */
		SLATE_EVENT(FOnIsDebugInfoEnabled, OnIsDebugInfoEnabled)
		/**
		 * Gets the name of the message log listing that receives the view's notifications. Called by the default
		 * GetLogListingName, when a Find command finds no event. Without it (or with NAME_None) the view sends no
		 * notification.
		 */
		SLATE_EVENT(FOnGetLogListingName, OnGetLogListingName)
		/**
		 * Fills the settings a session of the view starts with. Called by the default LoadSettings, on each Reset, with
		 * the default values in OutSettings; leave a member unchanged to keep its default. Without it the defaults apply.
		 */
		SLATE_EVENT(FOnLoadSettings, OnLoadSettings)
		/**
		 * Saves one setting. Called by the default SaveSetting, with its arguments: save only the member named by
		 * Setting, and only when its value differs from the stored one (see SaveSetting). Without it no setting is
		 * saved.
		 */
		SLATE_EVENT(FOnSaveSetting, OnSaveSetting)
		/**
		 * Gets the start time of the viewport for one auto-scroll update. Called by the default
		 * AlignAutoScrollStartTime, with the view's viewport, its current auto-scroll frame alignment and viewport offset
		 * (see FSettings::AutoScrollFrameAlignment and FSettings::AutoScrollViewportOffsetPercent) and the
		 * DefaultStartTime of AlignAutoScrollStartTime.
		 * Also called when the frame alignment is negative (None in the menu); return DefaultStartTime then, and for no
		 * alignment. Without it the view does no frame alignment.
		 */
		SLATE_EVENT(FOnAlignAutoScrollStartTime, OnAlignAutoScrollStartTime)
		/**
		 * Fills the options the Go To Time dialog opens with. Called by the default LoadGoToTimeSettings, each time the
		 * dialog opens, with the default values in OutSettings; leave a member unchanged to keep its default. Without it
		 * the defaults apply.
		 */
		SLATE_EVENT(FOnLoadGoToTimeSettings, OnLoadGoToTimeSettings)
		/**
		 * Saves the options of the Go To Time dialog. Called by the default SaveGoToTimeSettings, on each navigation
		 * from the dialog, with every member. Without it the options are not saved.
		 */
		SLATE_EVENT(FOnSaveGoToTimeSettings, OnSaveGoToTimeSettings)
	SLATE_END_ARGS()

	/**
	 * Construct this widget. It calls CreateMainGraphTrack, adds the Go To Time feature, builds the toolbars, creates
	 * the command list (BindCommands) and registers the Quick Find tab spawner. It does not reset the view; call
	 * Reset(true) after it.
	 *
	 * @param InArgs     The declaration data for this widget
	 * @param InViewName The name of the view (see GetName). Extenders and their per-view settings identify the
	 *                   view by this name: give each view a name of its own, and use the name of an Insights host
	 *                   only for that host's view. The id of the view's Quick Find tab is made from the name, with
	 *                   a numeric suffix if that id is already registered or the name is None.
	 */
	UE_API void Construct(const FArguments& InArgs, FName InViewName);

	/** Gets the name of the view. */
	virtual const FName& GetName() const override { return ViewName; }

	/** Gets the time ruler track. It includes the custom time markers (ones user can drag with mouse). */
	TSharedRef<FTimeRulerTrack> GetTimeRulerTrack() { return TimeRulerTrack; }
	const TSharedRef<const FTimeRulerTrack> GetTimeRulerTrack() const { return TimeRulerTrack; }

	/** Gets the default time marker: the time marker that GetTimeMarker and SetTimeMarker read and set. */
	TSharedRef<FTimeMarker> GetDefaultTimeMarker() { return DefaultTimeMarker; }
	const TSharedRef<const FTimeMarker> GetDefaultTimeMarker() const { return DefaultTimeMarker; }

	/**
	 * Starts a new session of the view. Unless bIsFirstReset is true, it first calls OnEndSession on the extenders;
	 * last, it calls OnBeginSession on the extenders. In between, it loads and applies the settings (LoadSettings),
	 * removes every track and overlay widget, adds the time ruler track and the default tracks (AddDefaultTracks),
	 * and resets the viewport, the time marker, the event filter and the input, selection and hover state.
	 * Call Reset(true) once after constructing the view, and Reset() when the session changes.
	 *
	 * @param bIsFirstReset True for the first reset after construction, when there is no session to end.
	 */
	UE_API void Reset(bool bIsFirstReset = false);

	/**
	 * Ticks this widget.  Override in derived classes, but always call the parent implementation.
	 *
	 * @param  AllottedGeometry The space allotted for this widget
	 * @param  InCurrentTime  Current absolute real time
	 * @param  InDeltaTime  Real time passed since last tick
	 */
	UE_API virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	UE_API virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	/**
	 * The system calls this method to notify the widget that a mouse button was pressed within it. This event is bubbled.
	 *
	 * @param MyGeometry The Geometry of the widget receiving the event
	 * @param MouseEvent Information about the input event
	 *
	 * @return Whether the event was handled along with possible requests for the system to take action.
	 */
	UE_API virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/**
	 * The system calls this method to notify the widget that a mouse button was release within it. This event is bubbled.
	 *
	 * @param MyGeometry The Geometry of the widget receiving the event
	 * @param MouseEvent Information about the input event
	 *
	 * @return Whether the event was handled along with possible requests for the system to take action.
	 */
	UE_API virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/**
	 * Called when a mouse button is double clicked.  Override this in derived classes.
	 *
	 * @param  InMyGeometry  Widget geometry
	 * @param  InMouseEvent  Mouse button event
	 *
	 * @return  Returns whether the event was handled, along with other possible actions
	 */
	UE_API virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/**
	 * The system calls this method to notify the widget that a mouse moved within it. This event is bubbled.
	 *
	 * @param MyGeometry The Geometry of the widget receiving the event
	 * @param MouseEvent Information about the input event
	 *
	 * @return Whether the event was handled along with possible requests for the system to take action.
	 */
	UE_API virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/**
	 * The system will use this event to notify a widget that the cursor has entered it. This event is NOT bubbled.
	 *
	 * @param MyGeometry The Geometry of the widget receiving the event
	 * @param MouseEvent Information about the input event
	 */
	UE_API virtual void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/**
	 * The system will use this event to notify a widget that the cursor has left it. This event is NOT bubbled.
	 *
	 * @param MouseEvent Information about the input event
	 */
	UE_API virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;

	/**
	 * Called when the mouse wheel is spun. This event is bubbled.
	 *
	 * @param  MouseEvent  Mouse event
	 *
	 * @return  Returns whether the event was handled, along with other possible actions
	 */
	UE_API virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/**
	 * Called when the system wants to know which cursor to display for this Widget.  This event is bubbled.
	 *
	 * @return  The cursor requested (can be None.)
	 */
	UE_API virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override;

	virtual bool SupportsKeyboardFocus() const override { return true; }
	UE_API virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	UE_API virtual FReply OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// ITimingViewSession interface

	virtual void AddTopDockedTrack(TSharedPtr<FBaseTimingTrack> Track) override { AddTrack(Track, ETimingTrackLocation::TopDocked); }
	virtual bool RemoveTopDockedTrack(TSharedPtr<FBaseTimingTrack> Track) override { return RemoveTrack(Track); }

	virtual void AddBottomDockedTrack(TSharedPtr<FBaseTimingTrack> Track) override { AddTrack(Track, ETimingTrackLocation::BottomDocked); }
	virtual bool RemoveBottomDockedTrack(TSharedPtr<FBaseTimingTrack> Track) override { return RemoveTrack(Track); }

	virtual void AddScrollableTrack(TSharedPtr<FBaseTimingTrack> Track) override { AddTrack(Track, ETimingTrackLocation::Scrollable); }
	virtual bool RemoveScrollableTrack(TSharedPtr<FBaseTimingTrack> Track) override { return RemoveTrack(Track); }
	UE_API virtual void InvalidateScrollableTracksOrder() override;

	virtual void AddForegroundTrack(TSharedPtr<FBaseTimingTrack> Track) override { AddTrack(Track, ETimingTrackLocation::Foreground); }
	virtual bool RemoveForegroundTrack(TSharedPtr<FBaseTimingTrack> Track) override { return RemoveTrack(Track); }

	UE_API virtual void AddTrack(TSharedPtr<FBaseTimingTrack> Track, ETimingTrackLocation Location) override;
	UE_API virtual bool RemoveTrack(TSharedPtr<FBaseTimingTrack> Track) override;

	UE_API virtual TSharedPtr<FBaseTimingTrack> FindTrack(uint64 InTrackId) override;
	UE_API virtual void EnumerateTracks(TFunctionRef<void(TSharedPtr<FBaseTimingTrack> Track)> Callback) override;

	UE_API virtual double GetTimeMarker() const override;
	UE_API virtual void SetTimeMarker(double InTimeMarker) override;
	UE_API virtual void SetAndCenterOnTimeMarker(double InTimeMarker) override;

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

	UE_API virtual void PreventThrottling() override;
	UE_API virtual void AddOverlayWidget(const TSharedRef<SWidget>& InWidget) override;

	virtual const TArray<TUniquePtr<ITimingEventRelation>>& GetCurrentRelations() const override { return CurrentRelations; }
	virtual TArray<TUniquePtr<ITimingEventRelation>>& EditCurrentRelations() override { return CurrentRelations; }
	virtual void AddRelation(TUniquePtr<ITimingEventRelation>& Relation) override { CurrentRelations.Add(MoveTemp(Relation)); }
	UE_API virtual void ClearRelations() override;

	////////////////////////////////////////////////////////////////////////////////////////////////////

	/**
	 * Calls Callback for each track of the top docked, scrollable, bottom docked and foreground lists, in that order
	 * and in display order within each list. The callback returns true to continue the enumeration.
	 */
	UE_API void EnumerateAllTracks(TFunctionRef<bool(const TSharedPtr<FBaseTimingTrack>&)> Callback);

	/**
	 * Gets the tracks at one location (Scrollable, TopDocked, BottomDocked or Foreground), in display order.
	 * For any other value, it returns an empty list.
	 */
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

	/**
	 * Moves a track to NewLocation, then calls HandleTrackVisibilityChanged. Does nothing if NewLocation is not one of
	 * the track's valid locations or is its current location.
	 */
	UE_API void ChangeTrackLocation(TSharedRef<FBaseTimingTrack> Track, ETimingTrackLocation NewLocation);

	/** Returns true if NewLocation is one of the valid locations of the track. */
	UE_API bool CanChangeTrackLocation(TSharedRef<FBaseTimingTrack> Track, ETimingTrackLocation NewLocation) const;

	/**
	 * Updates the view after the visibility of one or more tracks changed: clears the hovered and selected track and
	 * event, broadcasting each change, hides the tooltip, then broadcasts OnTrackVisibilityChanged. Call it after
	 * changing track visibility. An override calls the base implementation first.
	 */
	UE_API virtual void HandleTrackVisibilityChanged();

	////////////////////////////////////////////////////////////////////////////////////////////////////

	/** Gets the viewport: the visible time range, the horizontal scale and the vertical scroll position. */
	const FTimingTrackViewport& GetViewport() const { return Viewport; }

	/**
	 * Gets the position of the mouse cursor in the local space of the widget, as of the last mouse move, or the last
	 * mouse button press or release that no track handled. It is zero after a Reset and after the cursor leaves the
	 * widget while the widget does not capture the mouse.
	 */
	const FVector2D& GetMousePosition() const { return MousePosition; }

	/** Gets the start time of the time selection, in seconds. */
	double GetSelectionStartTime() const { return SelectionStartTime; }
	/** Gets the end time of the time selection, in seconds. */
	double GetSelectionEndTime() const { return SelectionEndTime; }

	/** Returns true while the user changes the time selection with the mouse. */
	bool IsSelecting() const { return bIsSelecting; }

	/** Returns true if Time is in the time selection, its start and end time included. */
	bool IsTimeSelectedInclusive(double Time) const { return Time >= SelectionStartTime && Time <= SelectionEndTime; }

	/**
	 * Turns auto-scroll on or off, and calls SaveSetting with ESetting::AutoScroll. Turning it on cancels the zoom
	 * animation.
	 */
	UE_API void SetAutoScroll(bool bOnOff);

	/** Scrolls vertically so that a track of the scrollable area is in view. The track must be in the scrollable area. */
	UE_API void BringScrollableTrackIntoView(const FBaseTimingTrack& Track);
	/**
	 * Scrolls a track of the scrollable area into view in the next ticks, once the layout of the tracks has settled.
	 * With a LaneDepth of 0 or more, it scrolls to that lane of the track instead of to the whole track.
	 */
	UE_API void BringScrollableTrackIntoViewDelayed(TSharedPtr<FBaseTimingTrack> Track, int32 LaneDepth = -1);
	/**
	 * Scrolls horizontally, at the current zoom level, so that the time interval is centered in the viewport, or
	 * starts at its left edge if it is longer than the viewport, then keeps the viewport within the horizontal scroll
	 * limits. Cancels the zoom animation.
	 */
	UE_API void CenterOnTimeInterval(double IntervalStartTime, double IntervalDuration);
	/**
	 * Zooms and scrolls horizontally so that the time interval fills the viewport, within the zoom limits, then keeps
	 * the viewport within the horizontal scroll limits. Cancels the zoom animation.
	 */
	UE_API void ZoomOnTimeInterval(double IntervalStartTime, double IntervalDuration);
	/** Sets the time selection to the time interval, adjusted by SnapTimeInterval, and broadcasts OnSelectionChanged. */
	UE_API void SelectTimeInterval(double IntervalStartTime, double IntervalDuration);
	/** Selects the time between the time marker and InTimeMarker, then moves the time marker to InTimeMarker. */
	UE_API void SelectToTimeMarker(double InTimeMarker);

	/** Gets the track under the mouse cursor, or null. */
	const TSharedPtr<FBaseTimingTrack> GetHoveredTrack() const { return HoveredTrack; }
	/** Gets the event under the mouse cursor, or null. */
	const TSharedPtr<const ITimingEvent> GetHoveredEvent() const { return HoveredEvent; }

	/** Gets the selected track, or null. */
	const TSharedPtr<FBaseTimingTrack> GetSelectedTrack() const { return SelectedTrack; }
	/** Gets the selected event, or null. */
	const TSharedPtr<const ITimingEvent> GetSelectedEvent() const { return SelectedEvent; }

	/**
	 * Selects a track, or clears the track selection with null. If the selected track changes, it broadcasts
	 * OnSelectedTrackChanged; with bBringTrackIntoView, it first scrolls a track of the scrollable area (or its parent
	 * track) into view.
	 */
	UE_API void SelectTimingTrack(const TSharedPtr<FBaseTimingTrack> InTrack, bool bBringTrackIntoView);
	/**
	 * Selects an event, or clears the event selection with null. If the selected event changes, it brings the new
	 * event into view as asked (vertically on the next tick), then lets the event's track update its stats, calls
	 * OnTimingEventSelected and broadcasts OnSelectedEventChanged.
	 */
	UE_API void SelectTimingEvent(const TSharedPtr<const ITimingEvent> InEvent, bool bBringEventIntoViewHorizontally, bool bBringEventIntoViewVertically = false);

	/** Gets the event filter of the view's tracks, or null when there is none. */
	const TSharedPtr<ITimingEventFilter> GetEventFilter() const { return TimingEventFilter; }
	/** Sets the event filter of the view's tracks (null for none) and invalidates the tracks so they are updated. */
	UE_API void SetEventFilter(const TSharedPtr<ITimingEventFilter> InEventFilter);

	/** Returns true if the event filter is an FTimingEventFilterByEventType for EventType. */
	UE_API bool IsFilterByEventType(const uint64 EventType) const;

	/** Gets the command list with the view's commands. It is created by Construct (BindCommands). */
	TSharedPtr<FUICommandList> GetCommandList() { return CommandList; }

	/**
	 * Adds a feature to the view (see ITimingViewFeature). The view keeps it until the view is destroyed. A feature
	 * added before the view creates its command list binds its commands in BindCommands; a feature added later binds
	 * them at once. Add each feature once, and not from a feature's callbacks.
	 * Construct adds the view's Go To Time feature right after CreateMainGraphTrack. For a feature added before that
	 * point, an extension that it adds after "QuickFind" comes before the Go To Time entry.
	 */
	UE_API void AddFeature(TSharedRef<ITimingViewFeature> InFeature);

	/** Closes the view's Quick Find tab, if it is open. */
	UE_API void CloseQuickFindTab();

	/**
	 * Gets the applied Quick Find filter: a copy of the Quick Find filter, made by its Filter All action and set on
	 * the tracks the view has at that time. It is null until then and after Clear Filters.
	 */
	TSharedPtr<FFilterConfigurator> GetFilterConfigurator() { return FilterConfigurator; }

	/** Gets all the tracks of the view, by track id. */
	const TMap<uint64, TSharedPtr<FBaseTimingTrack>>& GetAllTracks() const { return AllTracks; }

	/**
	 * Gets the analysis session the view shows, or null when there is none.
	 * The view reads the session duration and IsAnalysisComplete() from it and passes it to the extenders in Tick.
	 * Called at least once per tick, and by features each time they need the session; do not store the result across a
	 * Reset(). The default calls the OnGetAnalysisSession delegate if it is bound, else it returns null.
	 * While it returns null, the view does not update its valid time range or re-sort its scrollable tracks.
	 */
	UE_API virtual TSharedPtr<const TraceServices::IAnalysisSession> GetAnalysisSession() const;

protected:
	/** Returns true if the view hides empty tracks. */
	UE_API bool IsAutoHideEmptyTracksEnabled() const;

	/**
	 * Opens the view's Quick Find tab. The first time, it creates the Quick Find filters: start time, end time,
	 * duration and track, then those of ExtendQuickFindFilters, then those of the extenders.
	 */
	UE_API void QuickFind_Execute();

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(16.0f, 16.0f);
	}

	/**
	 * Creates the command list and maps the view's commands into it. Called once by Construct. An override calls
	 * the base implementation first, which registers FBaseTimingViewCommands, creates the list, maps the generic
	 * commands and then the commands of the features added so far, and then maps its own commands.
	 */
	UE_API virtual void BindCommands();

	/**
	 * Ends the session for the extenders before the view is destroyed: clears the track lists, the selected event
	 * and the custom filter configurator, then calls OnEndSession on the extenders. Calling it again does nothing.
	 * A derived class that registers per-view extenders calls it first in its destructor, before it unregisters
	 * them; the base destructor calls it too. Call it only from a destructor: the view must not be reset after it.
	 */
	UE_API void ShutdownSession();

	/**
	 * Makes the View Mode menu of the toolbar: its View Mode section, then the sections of ExtendViewModeMenu, then
	 * its Misc Settings section.
	 */
	UE_API TSharedRef<SWidget> MakeViewModeMenu();

	/**
	 * Opens the view's context menu at the screen position of MouseEvent: the hovered track's section and entries,
	 * then the view's section, then the entries of the extenders (ExtendGlobalContextMenu), with the extensions of
	 * the features (ITimingViewFeature::ExtendContextMenu) and of ExtendContextMenu.
	 */
	UE_API void ShowContextMenu(const FPointerEvent& MouseEvent);

	/** Clears the selected event, then selects the first event that matches the filter (see FindNextEvent). */
	UE_API void FindFirstEvent(bool bUseCustomFilter);
	/**
	 * Finds the closest event before the selected event (or the last event, with none selected) that matches the
	 * filter, then calls PostFindEvent with it. The filter is CustomFilterConfigurator if bUseCustomFilter is true,
	 * else the Quick Find filter; call it with false only after QuickFind_Execute has run.
	 */
	UE_API void FindPrevEvent(bool bUseCustomFilter);
	/**
	 * Finds the closest event after the selected event (or the first event, with none selected) that matches the
	 * filter, then calls PostFindEvent with it. The filter is CustomFilterConfigurator if bUseCustomFilter is true,
	 * else the Quick Find filter; call it with false only after QuickFind_Execute has run.
	 */
	UE_API void FindNextEvent(bool bUseCustomFilter);
	/** Clears the selected event, then selects the last event that matches the filter (see FindPrevEvent). */
	UE_API void FindLastEvent(bool bUseCustomFilter);
	/**
	 * Shows the result of a search. For an event, it selects the event, zooms on it, scrolls it into view and
	 * selects its track. For null, it sends "No event found!" to the message log named by GetLogListingName, if any.
	 */
	UE_API void PostFindEvent(TSharedPtr<const ITimingEvent> BestMatchEvent);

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
	 * A view whose CreateMainGraphTrack returns a track resets and adds it here.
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
	 * that aligns the viewport with a frame (see FSettings::AutoScrollFrameAlignment). The default calls the
	 * OnAlignAutoScrollStartTime delegate if it is bound, else it returns DefaultStartTime unchanged. The Auto-Scroll
	 * Options menu offers the frame alignment values in any case; without an override or that delegate they have no
	 * effect.
	 */
	UE_API virtual double AlignAutoScrollStartTime(double DefaultStartTime) const;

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
	 * built. The view's features have added their extensions to Extender before this is called.
	 * Anchor entries on the extension hooks of the view's own entries: "QuickFind", "GoToTime" and the
	 * section "TimingViewMisc", whose After hook places entries after the view's last entry. Entries at "QuickFind"
	 * and "GoToTime" go inside the view's section, so do not begin a section there (FMenuBuilder::BeginSection
	 * checks that no section is open); to add a section, use the After hook of "TimingViewMisc". An extension that
	 * this function adds after "QuickFind" comes after the Go To Time entry and its extensions; for the extensions of
	 * a feature, see AddFeature. The extender applies to the whole menu, including the hovered track's entries and
	 * submenus. The default adds nothing.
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
	 * Returns true if the view draws its debug info box over the tracks. The default calls the OnIsDebugInfoEnabled
	 * delegate if it is bound, else it returns false.
	 */
	UE_API virtual bool IsDebugInfoEnabled() const;

	/**
	 * Gets the name of the message log listing that receives the view's notifications, such as "No event found!"
	 * from the Find commands. With NAME_None the view sends no notification. The default calls the
	 * OnGetLogListingName delegate if it is bound, else it returns NAME_None.
	 */
	UE_API virtual FName GetLogListingName() const;

	/**
	 * Fills the settings a session of this view starts with. Called by Reset. OutSettings holds the default values
	 * on entry; leave a member unchanged to keep its default. The default calls the OnLoadSettings delegate if it is
	 * bound, else it leaves every member unchanged.
	 */
	UE_API virtual void LoadSettings(FSettings& OutSettings) const;

	/**
	 * Saves one setting after the user or a caller of a setter sets it. Save only the member named by Setting; the
	 * other members hold the view's current values, except DefaultZoomLevel, which is never saved and holds its
	 * default. The view calls this on every set, also when the value did not change (for example SetAutoScroll(false)
	 * on each tick while panning), so save only when the value differs from the stored one. Reset also calls it when
	 * it applies a loaded value that differs from the view's initial state; the value passed then equals the loaded
	 * one. The default calls the OnSaveSetting delegate if it is bound, else it saves nothing.
	 */
	UE_API virtual void SaveSetting(ESetting Setting, const FSettings& Settings);

	/**
	 * Fills the options the Go To Time dialog opens with. Called each time the dialog opens. OutSettings holds the
	 * default values on entry; leave a member unchanged to keep its default. The default calls the
	 * OnLoadGoToTimeSettings delegate if it is bound, else it leaves every member unchanged.
	 */
	UE_API virtual void LoadGoToTimeSettings(FGoToTimeSettings& OutSettings) const;

	/**
	 * Saves the options of the Go To Time dialog. Called on each navigation from the dialog, with every member, also
	 * when none changed. The default calls the OnSaveGoToTimeSettings delegate if it is bound, else it saves nothing.
	 */
	UE_API virtual void SaveGoToTimeSettings(const FGoToTimeSettings& Settings);

private:
	bool IsCompactModeEnabled() const;
	void ToggleCompactMode();

	void ToggleAutoHideEmptyTracks();

	bool IsPanningOnScreenEdgesEnabled() const;
	void TogglePanningOnScreenEdges();

	bool IsSmoothZoomingEnabled() const;
	void ToggleSmoothZooming();

	bool QuickFind_CanExecute() const;

	static const TCHAR* GetLocationName(ETimingTrackLocation Location);
	bool CheckTrackLocation(TSharedRef<FBaseTimingTrack> Track, ETimingTrackLocation Location) const;
	void UpdateScrollableTracksOrder();

	void ApplyAutoScroll();
	void ScrollAtPosY(float ScrollPosY);
	void BringIntoViewY(float InTopY, float InBottomY);
	void ScrollAtTime(double StartTime);
	void BringIntoView(double StartTime, double EndTime);

	const TSharedPtr<FBaseTimingTrack> GetTrackAt(float InPosX, float InPosY) const;

	TSharedRef<SWidget> MakeAutoScrollOptionsMenu();

	TSharedRef<SWidget> MakeAllTracksMenu();
	void CreateAllTracksMenu(FMenuBuilder& MenuBuilder);

	TSharedRef<SWidget> MakeCpuGpuTracksFilterMenu();

	TSharedRef<SWidget> MakeOtherTracksFilterMenu();
	bool ShowHideGraphTrack_IsChecked() const;
	void ShowHideGraphTrack_Execute();

	TSharedRef<SWidget> MakePluginTracksFilterMenu();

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
	// Phases of Tick, in the order Tick calls them

	/** Fades out the overscroll indicators of the four edges by the elapsed time. */
	void UpdateOverscroll(float InDeltaTime);

	/**
	 * First releases the auto-navigation hold once the viewport start time is within the horizontal scroll limits
	 * or the user has moved the viewport horizontally; then, unless panning, auto-scroll, that hold or auto-zoom is
	 * active, snaps the viewport elastically back into the horizontal scroll limits.
	 */
	void SnapToHorizontalScrollLimits();

	/**
	 * With a session, reads its duration. When the duration is neither infinite nor DBL_MAX and exceeds the end of
	 * the valid time range of the viewport, marks the clipped session time dirty if the old or the new end of that
	 * range is in the visible time range, then extends the range and updates the horizontal scroll bar.
	 */
	void UpdateSessionTime(const TSharedPtr<const TraceServices::IAnalysisSession>& Session);

	/**
	 * Turns auto-scroll off if the user is panning, then applies auto-scroll if it is on and its minimum delay has
	 * passed since the last update.
	 */
	void UpdateAutoScroll();

	/**
	 * While auto-navigation to the first data is pending: ends it if it is no longer wanted or auto-scroll is on;
	 * else, with a session and once per polling interval, searches the visible tracks for the first event from 20 s
	 * to the end of the session. If one is found, ends the navigation and, if the event starts after 30 s, cancels
	 * auto-zoom, scrolls to 5 s before it and sets the auto-navigation hold. If none is found and the analysis is
	 * complete, ends the navigation.
	 */
	void UpdateAutoNavToFirstData(const TSharedPtr<const TraceServices::IAnalysisSession>& Session, float InDeltaTime);

	/**
	 * Ticks the extenders allowed in the current mode (the deprecated Tick first, only with a session), then, if
	 * there is a session, re-sorts the scrollable tracks when their order is dirty.
	 */
	void TickExtenders(const TSharedPtr<const TraceServices::IAnalysisSession>& Session, double InCurrentTime, float InDeltaTime);

	/**
	 * Calls PreUpdate on every visible track (top docked, bottom docked, scrollable, foreground) and records the
	 * duration.
	 */
	void PreUpdateTracks(const ITimingTrackUpdateContext& UpdateContext);

	/**
	 * Positions the docked tracks and sets the docked offsets and separator lines, computes the scroll height
	 * (updating the vertical scroll bar when it changed) and fits the vertical scroll bar to the scrollable area.
	 * Returns true if the scroll height changed.
	 */
	bool UpdateTracksLayout(float HorizontalScrollBarHeight);

	/**
	 * Updates the Y positions of the scrollable tracks; while no track waits to be brought into view, adjusts the
	 * vertical scroll so that the selected visible scrollable track keeps its Y position unless the user scrolled
	 * vertically.
	 */
	void PositionScrollableTracksAndPinSelectedTrack();

	/**
	 * While a track waits to be brought into view, scrolls vertically to show it (and its requested lane) until the
	 * scroll position and the scroll height stay stable for three ticks in a row. Cancels the wait if the track is no
	 * longer valid, visible and scrollable.
	 */
	void BringDelayedVisibleTrackIntoView();

	/**
	 * Unless panning or a track waits to be brought into view, snaps the vertical scroll position back into its
	 * limits: at once if the scroll height or the vertical layout changed, else elastically.
	 */
	void SnapToVerticalScrollLimits(bool bScrollHeightChanged);

	/**
	 * Calls Update on every visible track (top docked, bottom docked, scrollable, foreground) and records the
	 * duration.
	 */
	void UpdateTracks(const ITimingTrackUpdateContext& UpdateContext);

	/**
	 * Calls PostUpdate on every visible track (top docked, bottom docked, scrollable, foreground) and records the
	 * duration.
	 */
	void PostUpdateTracks(const ITimingTrackUpdateContext& UpdateContext);

	/**
	 * Clears the hovered and selected flags of the visible tracks, then sets the hovered flag of the hovered track
	 * and the selected flag of the selected track, if any.
	 */
	void UpdateTracksHoveredAndSelectedFlags();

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
	TArray<Timing::ITimingViewExtender*> GetExtenders() const;

	FReply AllowTracksToProcessOnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);
	FReply AllowTracksToProcessOnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);
	FReply AllowTracksToProcessOnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);

	void SetTrackPosY(FBaseTimingTrack& Track, float TrackPosY) const;

	void FindMaxEvent();
	void FindMinEvent();
	TSharedPtr<const FBaseTimingTrack> FindPriorityTrack(FFilterConfiguratorNode& Node);
	void FilterAllTracks();
	void ClearFilters();

	TSharedRef<SDockTab> SpawnQuickFindTab(const FSpawnTabArgs& Args);
	bool CanSpawnQuickFindTab(const FSpawnTabArgs& Args) const;
	void PopulateTrackSuggestionList(const FString& Text, TArray<FString>& OutSuggestions);

	typedef TFunctionRef<void(TSharedPtr<const FBaseTimingTrack> Track)> EnumerateFilteredTracksCallback;
	void EnumerateFilteredTracks(TSharedPtr<FFilterConfigurator> FilterConfigurator, TSharedPtr<const FBaseTimingTrack> PriorityTrack, EnumerateFilteredTracksCallback Callback);

	/** The FilterConfigurator needs to be updated so that custom filters work correctly when analysis is still running
	  * and the values its filters depend on can change.
	  */
	void UpdateFilters();

	/** Gets the view's current values of the members of FSettings that ESetting names. */
	FSettings GetCurrentSettings() const;

	////////////////////////////////////////////////////////////

	/** The name of the view. */
	FName ViewName;

protected:
	/** The track's viewport. Encapsulates info about position and scale. */
	FTimingTrackViewport Viewport;

private:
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

	/** The default time marker: the time marker of GetTimeMarker and SetTimeMarker. */
	TSharedRef<FTimeMarker> DefaultTimeMarker;

protected:
	/** The main graph track, or null when CreateMainGraphTrack returns null. */
	TSharedPtr<FGraphTrack> GraphTrack;

	////////////////////////////////////////////////////////////

private:
	/** The extension overlay containing external sub-widgets */
	TSharedPtr<SOverlay> ExtensionOverlay;

	/** Horizontal scroll bar, used for scrolling timing events' viewport. */
	TSharedPtr<SScrollBar> HorizontalScrollBar;

	/** Vertical scroll bar, used for scrolling timing events' viewport. */
	TSharedPtr<SScrollBar> VerticalScrollBar;

	////////////////////////////////////////////////////////////

	/** The position of the mouse cursor (see GetMousePosition). */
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

protected:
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

private:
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

	/**
	 * The time selection, in seconds. SelectTimeInterval sets it and broadcasts OnSelectionChanged; a direct write
	 * broadcasts nothing.
	 */
	double SelectionStartTime = 0.0;
	double SelectionEndTime = 0.0;

protected:
	/** The track and the event the view last found under the mouse cursor, or null. */
	TSharedPtr<FBaseTimingTrack> HoveredTrack;
	TSharedPtr<const ITimingEvent> HoveredEvent;

	/**
	 * The selected track and event, or null. SelectTimingTrack and SelectTimingEvent change them and broadcast the
	 * change; a direct write broadcasts nothing.
	 */
	TSharedPtr<FBaseTimingTrack> SelectedTrack;
	TSharedPtr<const ITimingEvent> SelectedEvent;

private:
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

	/** The service delegates of FArguments, set by Construct. */
	FOnGetAnalysisSession OnGetAnalysisSessionDelegate;
	FOnIsDebugInfoEnabled OnIsDebugInfoEnabledDelegate;
	FOnGetLogListingName OnGetLogListingNameDelegate;
	FOnLoadSettings OnLoadSettingsDelegate;
	FOnSaveSetting OnSaveSettingDelegate;
	FOnAlignAutoScrollStartTime OnAlignAutoScrollStartTimeDelegate;
	FOnLoadGoToTimeSettings OnLoadGoToTimeSettingsDelegate;
	FOnSaveGoToTimeSettings OnSaveGoToTimeSettingsDelegate;

protected:
	/** The view's command list, created by BindCommands. */
	TSharedPtr<FUICommandList> CommandList;

private:
	/** The features of the view, in the order they were added (AddFeature). */
	TArray<TSharedRef<ITimingViewFeature>> Features;

	TArray<TUniquePtr<ITimingEventRelation>> CurrentRelations;

	TSharedPtr<FQuickFind> QuickFindVm;
	TSharedPtr<FFilterConfigurator> FilterConfigurator;

protected:
	/**
	 * A filter that a derived class sets to run a search from its context menu.
	 * FindFirstEvent, FindPrevEvent, FindNextEvent and FindLastEvent read it when bUseCustomFilter is true.
	 */
	TSharedPtr<FFilterConfigurator> CustomFilterConfigurator;

private:
	FName QuickFindTabId;
	bool bUpdateFilters = true;

protected:
	/** True if the view is in simplified mode (FArguments::SimplifiedMode). Set by Construct. */
	bool bIsSimplifiedMode = false;

private:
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

	/** True once ShutdownSession has run. It is never reset: only destruction follows. */
	bool bIsSessionShutDown = false;
};

} // namespace UE::Insights

#undef UE_API
