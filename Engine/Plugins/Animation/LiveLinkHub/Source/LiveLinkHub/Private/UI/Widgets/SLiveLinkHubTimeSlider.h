// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Recording/LiveLinkRecordingRangeHelpers.h"
#include "SSimpleTimeSlider.h"

/**
 * Live link hub slider for scrubbing playback and reporting the playhead position.
 * Additionally, it supports displaying currently buffered frames.
 */
class SLiveLinkHubTimeSlider : public SSimpleTimeSlider
{
public:

	SLATE_BEGIN_ARGS(SLiveLinkHubTimeSlider)
	{}
		/* The buffered frame size. */
		SLATE_ATTRIBUTE(UE::LiveLinkHub::RangeHelpers::Private::TRangeArray<double>, BufferRange)
		/** SimpleTimeSlider base args. */
		SLATE_ARGUMENT(SSimpleTimeSlider::FArguments, BaseArgs)
	SLATE_END_ARGS()

	/**
	 * Construct the widget
	 * 
	 * @param InArgs   A declaration from which to construct the widget
	 */
	void Construct(const FArguments& InArgs);

	/** Whether the current scrub should snap to whole frames (Ctrl held while dragging). */
	bool IsSnappingToFrames() const
	{
		return bSnapToFrames;
	}

protected:
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	/** Paint live link hub specific slider details. */
	void OnPaintExtendedSlider(bool bMirrorLabels, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const;
	
private:
	/** The frame buffer range to render. */
	TAttribute<UE::LiveLinkHub::RangeHelpers::Private::TRangeArray<double>> BufferRanges;

	/** Unsnapped scrub time in seconds, accumulated from mouse deltas so slow scrubbing can cross frame boundaries. */
	double ScrubTime = 0.0;

	/** Once slow scrubbing is used during a drag, the drag stays relative so releasing Shift doesn't jump the playhead back to the cursor. */
	bool bRelativeScrub = false;

	/** Whether Ctrl was held on the last scrub move. */
	bool bSnapToFrames = false;

	/** Scrub speed multiplier applied while Shift is held. */
	static constexpr double SlowScrubMultiplier = 0.1;
};