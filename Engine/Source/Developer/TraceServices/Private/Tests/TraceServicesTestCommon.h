// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_TESTS || defined(TRACESERVICES_WITH_TEST_COMMON)

#include "Common/TimelineStatistics.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Model/MonotonicTimeline.h"
#include "TraceServices/Model/TimingProfiler.h"

// Entry points into module internals for the tests in TraceServices/Tests, which the low level test build links from another module
namespace TraceServices::TestCommon
{

using FTimingEventTimeline = TMonotonicTimeline<FTimingProfilerEvent>;
using FTimerIndexAggregationResult = FTimelineStatistics::TAggregationResult<uint32, FAggregatedTimingStats>;

/** Runs FTimelineStatistics::CreateFrameStatsAggregation with each event's timer index as its bucket key. */
TRACESERVICES_API void CreateFrameStatsAggregationByTimerIndex(const TArray<const FTimingEventTimeline*>& Timelines, const TArray<FFrameData>& Frames, FTimerIndexAggregationResult& OutResult, int32 MaxFramesPerChunk = 0, bool bSkipMedian = false);

TRACESERVICES_API bool MatchBuildId(TConstArrayView<uint8> ImageId, TConstArrayView<uint8> BuildId);

} // namespace TraceServices::TestCommon

#endif // WITH_TESTS || defined(TRACESERVICES_WITH_TEST_COMMON)
