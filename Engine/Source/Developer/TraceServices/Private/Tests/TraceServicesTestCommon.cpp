// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TraceServicesTestCommon.h"

#if WITH_TESTS || defined(TRACESERVICES_WITH_TEST_COMMON)

#include "Common/SymbolHelper.h"
#include "Templates/SharedPointer.h"
#include "TraceServices/Common/CancellationToken.h"

namespace TraceServices::TestCommon
{

void CreateFrameStatsAggregationByTimerIndex(const TArray<const FTimingEventTimeline*>& Timelines, const TArray<FFrameData>& Frames, FTimerIndexAggregationResult& OutResult, int32 MaxFramesPerChunk, bool bSkipMedian)
{
	const auto TimerIndexBucketMapper = [](const FTimingProfilerEvent& Event) -> uint32
	{
		return Event.TimerIndex;
	};
	FTimelineStatistics::CreateFrameStatsAggregation(Timelines, TimerIndexBucketMapper, Frames, TSharedPtr<FCancellationToken>(), OutResult, 0.75, MaxFramesPerChunk, bSkipMedian);
}

bool MatchBuildId(TConstArrayView<uint8> ImageId, TConstArrayView<uint8> BuildId)
{
	return FSymbolHelper::MatchBuildId(ImageId, BuildId);
}

} // namespace TraceServices::TestCommon

#endif // WITH_TESTS || defined(TRACESERVICES_WITH_TEST_COMMON)
