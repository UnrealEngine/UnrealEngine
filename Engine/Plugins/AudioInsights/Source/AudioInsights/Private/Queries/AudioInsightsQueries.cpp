// Copyright Epic Games, Inc. All Rights Reserved.
#include "Queries/AudioInsightsQueries.h"

#include "AudioInsightsModule.h"
#include "AudioInsightsTimingViewExtender.h"
#include "AudioInsightsTraceModule.h"
#include "Cache/AudioInsightsCacheManager.h"
#include "CoreGlobals.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Providers/BookmarkTraceProvider.h"
#include "Providers/SoundTraceProvider.h"
#include "Queries/AudioInsightsQueryUtils.h"
#include "Templates/SharedPointer.h"

namespace UE::Audio::Insights::QueriesPrivate
{
	// Null until the module and its trace providers exist.
	template <typename ProviderType>
	TSharedPtr<const ProviderType> FindProvider()
	{
		FAudioInsightsModule* const AudioInsightsModule = FAudioInsightsModule::GetModulePtr();
		if (AudioInsightsModule == nullptr)
		{
			return nullptr;
		}

		const FTraceModule& TraceModule = static_cast<const FTraceModule&>(AudioInsightsModule->GetTraceModule());

		return TraceModule.FindAudioTraceProvider<ProviderType>();
	}
} // namespace UE::Audio::Insights::QueriesPrivate

namespace UE::Audio::Insights::Queries
{
	FAudioInsightsTimeInfo GetTimeInfo()
	{
		check(IsInGameThread());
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
		using namespace QueriesPrivate;

		check(IsInGameThread());
		TRACE_CPUPROFILER_EVENT_SCOPE(UE::Audio::Insights::Queries::FindBookmarks);

		const TSharedPtr<const FBookmarkTraceProvider> BookmarkProvider = FindProvider<FBookmarkTraceProvider>();
		if (!BookmarkProvider.IsValid())
		{
			return {};
		}

		return BookmarkProvider->FindBookmarks(InStartTime, InEndTime);
	}

	TArray<FAudioInsightsSound> FindSounds(const FAudioInsightsSoundFilter& InFilter)
	{
		using namespace QueriesPrivate;

		check(IsInGameThread());
		TRACE_CPUPROFILER_EVENT_SCOPE(UE::Audio::Insights::Queries::FindSounds);

		const TSharedPtr<const FSoundTraceProvider> SoundProvider = FindProvider<FSoundTraceProvider>();
		if (!SoundProvider.IsValid())
		{
			return {};
		}

		return SoundProvider->Find(InFilter);
	}

	TArray<FAudioInsightsHistorySeries> GetSoundHistory(const FAudioInsightsSoundFilter& InFilter, TConstArrayView<EAudioInsightsSoundParameter> InParameters, const double InStartTime, const double InEndTime)
	{
		using namespace QueriesPrivate;

		check(IsInGameThread());
		TRACE_CPUPROFILER_EVENT_SCOPE(UE::Audio::Insights::Queries::GetSoundHistory);

		if (!IsAudioDeviceIdInRange(InFilter.DeviceId))
		{
			return {};
		}

		const TSharedPtr<const FSoundTraceProvider> SoundProvider = FindProvider<FSoundTraceProvider>();
		if (!SoundProvider.IsValid())
		{
			return {};
		}

		return SoundProvider->GetHistory(InFilter, InParameters, InStartTime, InEndTime);
	}
} // namespace UE::Audio::Insights::Queries
