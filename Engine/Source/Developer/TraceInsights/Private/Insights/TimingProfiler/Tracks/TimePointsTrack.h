// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Fonts/SlateFontInfo.h"
#include "Math/Color.h"
#include "Styling/SlateBrush.h"

// TraceInsightsCore
#include "InsightsCore/Timing/ViewModels/BaseTimingTrack.h"

// TraceInsights
#include "Insights/TimingProfiler/Tracks/ThreadTimingTrackPrivate.h"

class FSlateFontMeasure;

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

/** Converts a 0xRRGGBBAA literal into a linear color, ignoring the alpha byte. */
constexpr FLinearColor MakeTimePointColor(uint32 RGBA)
{
	return FLinearColor(
		static_cast<float>((RGBA & 0xFF000000) >> 24) / 255.0f,
		static_cast<float>((RGBA & 0x00FF0000) >> 16) / 255.0f,
		static_cast<float>((RGBA & 0x0000FF00) >> 8) / 255.0f);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Clamps a vertical extent to the area of the viewport reserved for the given track location.
 *
 * @param Viewport			The viewport whose reserved areas the extent is clamped to.
 * @param Location			The location of the track the extent belongs to.
 * @param InOutY1			Top of the extent; raised to the top of the reserved area.
 * @param InOutY2			Bottom of the extent; lowered to the bottom of the reserved area.
 */
void ClampTrackExtentToViewport(const FTimingTrackViewport& Viewport, ETimingTrackLocation Location, float& InOutY1, float& InOutY2);

////////////////////////////////////////////////////////////////////////////////////////////////////

struct FTimePointBoxInfo
{
	float X = 0.0f;
	float W = 0.0f;
	FLinearColor Color = FLinearColor::White;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

struct FTimePointTextInfo
{
	float X = 0.0f;
	FLinearColor Color = FLinearColor::White;
	FString Text;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Base class for tracks that draw one vertical line per point in time, each optionally labeled in
 * the horizontal gap that follows it.
 *
 * The track holds no timing events; it is not hit-testable and does not take part in event search.
 * Derived classes fill the box and text caches from a FTimePointsTrackBuilder in PreUpdate().
 */
class FTimePointsTrack : public FThreadTimingTrackImpl
{
	friend class FTimePointsTrackBuilder;
	INSIGHTS_DECLARE_RTTI(FTimePointsTrack, FThreadTimingTrackImpl)

public:
	explicit FTimePointsTrack(FThreadTimingSharedState& InSharedState, const FString& InName, uint32 InTimelineIndex, uint32 InThreadId);

	virtual void Reset() override;

	virtual void Draw(const ITimingTrackDrawContext& Context) const override;
	virtual void PostDraw(const ITimingTrackDrawContext& Context) const override;

	virtual void BuildDrawState(ITimingEventsTrackDrawStateBuilder& Builder, const ITimingTrackUpdateContext& Context) override {}
	virtual void BuildFilteredDrawState(ITimingEventsTrackDrawStateBuilder& Builder, const ITimingTrackUpdateContext& Context) override {}

	virtual const TSharedPtr<const ITimingEvent> GetEvent(float InPosX, float InPosY, const FTimingTrackViewport& Viewport) const override { return nullptr; }
	virtual const TSharedPtr<const ITimingEvent> SearchEvent(const FTimingEventSearchParameters& InSearchParameters) const override { return nullptr; }

protected:
	/** Whether the vertical lines extend over the parent track, at the current zoom level. */
	virtual bool AreLinesExtended(const FTimingTrackViewport& Viewport) const = 0;

	/**
	 * Returns the opacity of the vertical lines.
	 *
	 * @param bExtended		The result of AreLinesExtended() for the viewport being drawn.
	 */
	virtual float GetLinesOpacity(bool bExtended) const = 0;

	void ResetCache();

protected:
	TArray<FTimePointBoxInfo> Boxes;
	TArray<FTimePointTextInfo> Texts;

	const FSlateBrush* WhiteBrush;
	const FSlateFontInfo Font;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Builds the box and text caches of a FTimePointsTrack.
 *
 * Points are expected in increasing time order. Points landing within a pixel of each other are
 * merged into a single box when they share a color.
 */
class FTimePointsTrackBuilder
{
public:
	explicit FTimePointsTrackBuilder(FTimePointsTrack& InTrack, const FTimingTrackViewport& InViewport, float InFontScale);

	virtual ~FTimePointsTrackBuilder() = default;

	/**
	 * Non-copyable
	 */
	FTimePointsTrackBuilder(const FTimePointsTrackBuilder&) = delete;
	FTimePointsTrackBuilder& operator=(const FTimePointsTrackBuilder&) = delete;

	/**
	 * Caches the pending box, if any.
	 *
	 * @param NextPointTime		Time of the first point past the right edge of the viewport, or a
	 *							negative value if there is none.
	 */
	void Flush(double NextPointTime = -1.0);

protected:
	/** Adds a vertical line at Time, in Color. */
	void AddTimePoint(double Time, const FLinearColor& Color);

	/**
	 * Returns the label for the gap that follows the box being flushed, or an empty string for no
	 * label. The label is truncated to the width available before the next box.
	 *
	 * @param NextPointTime		Time of the point that ends the gap, or a negative value if the gap
	 *							runs to the right edge of the viewport.
	 */
	virtual FString MakeLabel(double NextPointTime) const = 0;

	/** Time of the most recent point added to the pending box. */
	double GetLastPointTime() const { return LastPointTime; }

private:
	void Flush(float AvailableTextW, double NextPointTime);

private:
	FTimePointsTrack& Track;
	const FTimingTrackViewport& Viewport;

	const TSharedRef<FSlateFontMeasure> FontMeasureService;
	const FSlateFontInfo Font;
	const float FontScale;

	float LastX1 = 0.0f;
	float LastX2 = 0.0f;
	FLinearColor LastColor = FLinearColor::White;

	double LastPointTime = -1.0;

	bool bHasPendingBox = false;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
