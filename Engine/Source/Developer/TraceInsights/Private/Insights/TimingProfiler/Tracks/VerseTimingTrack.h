// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// TraceInsights
#include "Insights/TimingProfiler/Tracks/ThreadTimingTrackPrivate.h"
#include "Insights/TimingProfiler/Tracks/TimePointsTrack.h"
#include "Insights/TimingProfiler/ViewModels/VerseTimerName.h"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

class FVerseTimingTrack : public FThreadTimingTrackImpl
{
	INSIGHTS_DECLARE_RTTI(FVerseTimingTrack, FThreadTimingTrackImpl)

public:
	static constexpr uint32 VerseThreadId = uint32('VRSE');

	explicit FVerseTimingTrack(FThreadTimingSharedState& InSharedState, const FString& InName, uint32 InTimelineIndex)
		: FThreadTimingTrackImpl(InSharedState, InName, nullptr, InTimelineIndex, VerseThreadId)
	{
	}

	virtual void PreUpdate(const ITimingTrackUpdateContext& Context) override;

protected:
	virtual FStringView GetTimerDisplayName(const TraceServices::FTimingProfilerTimer& Timer) const override;
	virtual void PreInitTooltip(FTooltipDrawState& InOutTooltip, const TraceServices::FTimingProfilerTimer& Timer) const override;

private:
	/** How timer names are rendered on this track; refreshed from the settings on every update. */
	EVerseTimerNameDisplayMode VerseTimerNameMode = EVerseTimerNameDisplayMode::FunctionOnly;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FVerseSamplePointsTimingTrack : public FTimePointsTrack
{
	INSIGHTS_DECLARE_RTTI(FVerseSamplePointsTimingTrack, FTimePointsTrack)

public:
	explicit FVerseSamplePointsTimingTrack(FThreadTimingSharedState& InSharedState, const FString& InName, uint32 InTimelineIndex)
		: FTimePointsTrack(InSharedState, InName, InTimelineIndex, FVerseTimingTrack::VerseThreadId)
	{
	}

	virtual void PreUpdate(const ITimingTrackUpdateContext& Context) override;

protected:
	virtual bool AreLinesExtended(const FTimingTrackViewport& Viewport) const override;
	virtual float GetLinesOpacity(bool bExtended) const override { return bExtended ? 0.35f : 0.75f; }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FVerseSamplePointsTrackBuilder : public FTimePointsTrackBuilder
{
public:
	explicit FVerseSamplePointsTrackBuilder(FVerseSamplePointsTimingTrack& InTrack, const FTimingTrackViewport& InViewport, float InFontScale)
		: FTimePointsTrackBuilder(InTrack, InViewport, InFontScale)
	{
	}

	/** Adds a vertical line for a sample point. */
	void AddSamplePoint(double Time, TraceServices::EVerseSampleType Type);

protected:
	/** Labels the gap after a sample point with the time until the next one. */
	virtual FString MakeLabel(double NextPointTime) const override;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
