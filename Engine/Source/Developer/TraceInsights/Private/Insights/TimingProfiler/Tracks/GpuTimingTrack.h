// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// TraceInsights
#include "Insights/TimingProfiler/Tracks/ThreadTimingTrackPrivate.h"
#include "Insights/TimingProfiler/Tracks/TimePointsTrack.h"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

class FGpuTimingTrack : public FThreadTimingTrackImpl
{
	INSIGHTS_DECLARE_RTTI(FGpuTimingTrack, FThreadTimingTrackImpl)

public:
	static constexpr uint32 Gpu1ThreadId = uint32('GPU1');
	static constexpr uint32 Gpu2ThreadId = uint32('GPU2');

public:
	explicit FGpuTimingTrack(FThreadTimingSharedState& InSharedState, const FString& InName, const TCHAR* InGroupName, uint32 InTimelineIndex, uint32 InThreadId)
		: FThreadTimingTrackImpl(InSharedState, InName, InGroupName, InTimelineIndex, InThreadId)
	{
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FGpuQueueTimingTrack : public FThreadTimingTrackImpl
{
	INSIGHTS_DECLARE_RTTI(FGpuQueueTimingTrack, FThreadTimingTrackImpl)

public:
	explicit FGpuQueueTimingTrack(FThreadTimingSharedState& InSharedState, const FString& InName, uint32 InTimelineIndex, uint32 InQueueId)
		: FThreadTimingTrackImpl(InSharedState, InName, nullptr, InTimelineIndex, InQueueId)
	{
	}

	uint32 GetQueueId() const { return GetThreadId(); }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FGpuQueueWorkTimingTrack : public FThreadTimingTrackImpl
{
	INSIGHTS_DECLARE_RTTI(FGpuQueueWorkTimingTrack, FThreadTimingTrackImpl)

public:
	explicit FGpuQueueWorkTimingTrack(FThreadTimingSharedState& InSharedState, const FString& InName, uint32 InTimelineIndex, uint32 InQueueId);

	uint32 GetQueueId() const { return GetThreadId(); }

	virtual void Reset() override;
	virtual void Draw(const ITimingTrackDrawContext& Context) const override;
	virtual void PostDraw(const ITimingTrackDrawContext& Context) const override;

	virtual void BuildDrawState(ITimingEventsTrackDrawStateBuilder& Builder, const ITimingTrackUpdateContext& Context) override;

private:
	void DrawLineEvents(const ITimingTrackDrawContext& Context, const float OffsetY) const;

private:
	/** Work events excluding GpuWait; drives the idle overlays so that waits are shaded as idle. */
	TSharedRef<struct FTimingEventsTrackDrawState> BusyDrawState;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FGpuFencesTimingTrack : public FTimePointsTrack
{
	INSIGHTS_DECLARE_RTTI(FGpuFencesTimingTrack, FTimePointsTrack)

public:
	explicit FGpuFencesTimingTrack(FThreadTimingSharedState& InSharedState, const FString& InName, uint32 InQueueId);

	uint32 GetQueueId() const { return GetThreadId(); }

	virtual void PreUpdate(const ITimingTrackUpdateContext& Context) override;

protected:
	virtual bool AreLinesExtended(const FTimingTrackViewport& Viewport) const override;
	virtual float GetLinesOpacity(bool bExtended) const override { return 0.25f; }
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FGpuFencesTrackBuilder : public FTimePointsTrackBuilder
{
public:
	explicit FGpuFencesTrackBuilder(FGpuFencesTimingTrack& InTrack, const FTimingTrackViewport& InViewport, float InFontScale)
		: FTimePointsTrackBuilder(InTrack, InViewport, InFontScale)
	{
	}

	/** Adds a vertical line for a fence. The fence value labels the gap that follows the line. */
	void AddFence(double Timestamp, TraceServices::EGpuFenceType Type, const TCHAR* Text);

protected:
	virtual FString MakeLabel(double NextPointTime) const override { return PendingText; }

private:
	FString PendingText;
};

} // namespace UE::Insights::TimingProfiler
