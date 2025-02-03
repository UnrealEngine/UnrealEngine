// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// TraceInsights
#include "Insights/MemoryProfiler/Tracks/MemoryGraphSeries.h"
#include "Insights/MemoryProfiler/ViewModels/MemoryTag.h"
#include "Insights/MemoryProfiler/ViewModels/MemoryTracker.h"

namespace UE::Insights::MemoryProfiler
{

class FMemTagGraphSeries : public FMemoryGraphSeries
{
	INSIGHTS_DECLARE_RTTI(FMemTagGraphSeries, FMemoryGraphSeries)

public:
	FMemTagGraphSeries(FMemoryTrackerId InTrackerId, FMemoryTagSetId InTagSetId, FMemoryTagId InTagId);
	virtual ~FMemTagGraphSeries();

	virtual FString FormatValue(double Value) const override;
	virtual void PreUpdate(FGraphTrack& GraphTrack, const FTimingTrackViewport& Viewport) override;
	virtual void Update(FGraphTrack& GraphTrack, const FTimingTrackViewport& Viewport) override;

	FMemoryTrackerId GetTrackerId() const { return TrackerId; }
	FMemoryTagSetId GetTagSetId() const { return TagSetId; }
	FMemoryTagId GetTagId() const { return TagId; }

private:
	FMemoryTrackerId TrackerId = FMemoryTracker::InvalidTrackerId; // LLM tracker id
	FMemoryTagSetId TagSetId = FMemoryTagSet::InvalidTagSetId; // LLM tag set id
	FMemoryTagId TagId = FMemoryTag::InvalidTagId; // LLM tag id
};

} // namespace UE::Insights::MemoryProfiler
