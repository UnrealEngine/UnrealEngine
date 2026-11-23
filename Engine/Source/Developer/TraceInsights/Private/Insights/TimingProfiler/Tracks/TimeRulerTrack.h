// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Fonts/SlateFontInfo.h"
#include "Templates/SharedPointer.h"

// TraceInsightsCore
#include "InsightsCore/Timing/ViewModels/BaseTimingTrack.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewSession.h"

#define UE_API TRACEINSIGHTS_API

class FMenuBuilder;
struct FSlateBrush;

class FTimingTrackViewport;

namespace UE::Insights::TimingProfiler
{

class FTimeMarker;

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * The time ruler of a timing view. Draws tick marks and time labels for the visible time range, the time at the
 * mouse position (beside the selected time range while a selection is made) and the time markers. A time marker can
 * be dragged (scrubbing) or moved to the mouse time from the context menu.
 */
class FTimeRulerTrack : public FBaseTimingTrack
{
	INSIGHTS_DECLARE_RTTI(FTimeRulerTrack, FBaseTimingTrack, UE_API)

public:
	/**
	 * Call Reset() before the track is first updated or drawn: the constructor does not set the selection and the
	 * scrubbing state.
	 */
	UE_API FTimeRulerTrack();
	UE_API virtual ~FTimeRulerTrack();

	/**
	 * Clears the selection, removes all time markers, ends scrubbing (without calling StopDragging() on the scrubbed
	 * marker) and restores the default height.
	 */
	UE_API virtual void Reset() override;

	UE_API void SetSelection(const bool bInIsSelecting, const double InSelectionStartTime, const double InSelectionEndTime);

	TArray<TSharedRef<FTimeMarker>>& GetTimeMarkers() { return TimeMarkers; }
	const TArray<TSharedRef<FTimeMarker>>& GetTimeMarkers() const { return TimeMarkers; }
	UE_API void AddTimeMarker(TSharedRef<FTimeMarker> InTimeMarker);
	UE_API void RemoveTimeMarker(TSharedRef<FTimeMarker> InTimeMarker);
	UE_API void RemoveAllTimeMarkers();

	UE_API TSharedPtr<FTimeMarker> GetTimeMarkerByName(const FString& InTimeMarkerName);
	/**
	 * Returns the visible time marker closest to InPosition, if InPosition is on the marker area at the top of the ruler
	 * and near enough to a marker.
	 */
	UE_API TSharedPtr<FTimeMarker> GetTimeMarkerAtPos(const FVector2D& InPosition, const FTimingTrackViewport& InViewport);

	bool IsScrubbing() const { return bIsScrubbing; }
	TSharedRef<FTimeMarker> GetScrubbingTimeMarker() { return TimeMarkers.Last(); }
	/** Starts dragging InTimeMarker. It becomes the last time marker, so it is drawn on top of the others. */
	UE_API void StartScrubbing(TSharedRef<FTimeMarker> InTimeMarker);
	UE_API void StopScrubbing();

	UE_API virtual void PostUpdate(const ITimingTrackUpdateContext& Context) override;
	UE_API void Draw(const ITimingTrackDrawContext& Context) const override;
	UE_API void PostDraw(const ITimingTrackDrawContext& Context) const override;

	UE_API virtual void BuildContextMenu(FMenuBuilder& MenuBuilder) override;

private:
	UE_API void DrawTimeMarker(const ITimingTrackDrawContext& Context, const FTimeMarker& TimeMarker) const;
	UE_API void ContextMenu_MoveTimeMarker_Execute(TSharedRef<FTimeMarker> InTimeMarker);

private:
	// Slate resources
	const FSlateBrush* WhiteBrush;
	const FSlateFontInfo Font;

	bool bIsSelecting;
	double SelectionStartTime;
	double SelectionEndTime;

	// The last time value at mouse position. Updated in PostDraw.
	mutable double CrtMousePosTime;

	// The smoothed width of "the text at mouse position" to avoid flickering. Updated in PostDraw.
	mutable float CrtMousePosTextWidth;

	/**
	 * The sorted list of all registered time markers. It defines the draw order of time markers.
	 * The time marker currently scrubbing will be moved at the end of the list in order to be displayed on top of other markers.
	 */
	TArray<TSharedRef<FTimeMarker>> TimeMarkers;

	TSharedPtr<FTimeMarker> ScrubbingTimeMarker;

	/** True if the user is currently dragging a time marker. */
	bool bIsScrubbing;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler

#undef UE_API
