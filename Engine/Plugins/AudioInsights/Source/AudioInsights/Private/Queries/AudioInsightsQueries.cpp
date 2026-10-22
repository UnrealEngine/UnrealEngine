// Copyright Epic Games, Inc. All Rights Reserved.
#include "Queries/AudioInsightsQueries.h"

#include "AudioInsightsModule.h"
#include "AudioInsightsTimingViewExtender.h"
#include "AudioInsightsTraceModule.h"
#include "Cache/AudioInsightsCacheManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Providers/BookmarkTraceProvider.h"

namespace UE::Audio::Insights::Queries
{
	FAudioInsightsTimeInfo GetTimeInfo()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UE::Audio::Insights::Queries::GetTimeInfo);

		FAudioInsightsModule* const AudioInsightsModule = FAudioInsightsModule::GetModulePtr();
		
		if (AudioInsightsModule == nullptr)
		{
			return {};
		}

		const FAudioInsightsCacheManager& CacheManager = AudioInsightsModule->GetCacheManager();
		
		const bool bHasCachedData = CacheManager.GetNumUsedChunks() > 0u;

		return FAudioInsightsTimeInfo{
			.CacheStartTime = bHasCachedData ? CacheManager.GetCacheStartTimeStamp() : 0.0,
			.CacheEndTime   = bHasCachedData ? CacheManager.GetCacheEndTimeStamp() : 0.0,
			.bIsCachePaused = AudioInsightsModule->GetTimingViewExtender().GetMessageCacheAndProcessingStatus() != ECacheAndProcess::Latest,
			.bHasCachedData = bHasCachedData };
	}

	TArray<FAudioInsightsBookmark> FindBookmarks(const double InStartTime, const double InEndTime)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UE::Audio::Insights::Queries::FindBookmarks);

		FAudioInsightsModule* const AudioInsightsModule = FAudioInsightsModule::GetModulePtr();
		if (AudioInsightsModule == nullptr)
		{
			return {};
		}

		const FTraceModule& TraceModule = static_cast<const FTraceModule&>(AudioInsightsModule->GetTraceModule());
		const TSharedPtr<const FBookmarkTraceProvider> BookmarkProvider = TraceModule.FindAudioTraceProvider<FBookmarkTraceProvider>();
		if (!BookmarkProvider.IsValid())
		{
			return {};
		}

		return BookmarkProvider->FindBookmarks(InStartTime, InEndTime);
	}
} // namespace UE::Audio::Insights::Queries
