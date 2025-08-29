// Copyright Epic Games, Inc. All Rights Reserved.
#include "Cache/AudioInsightsCacheManager.h"

#include "AudioInsightsModule.h"

namespace UE::Audio::Insights
{
	namespace CacheManagerPrivate
	{
		constexpr uint32 MaxChunkSize = 1 << 20; // 1mB
		constexpr uint32 NumChunks = 32u; // 32 mB total
	}

	FAudioInsightsCacheManager::FAudioInsightsCacheManager()
		: Allocator(8 << 20) // 8mB for storage of pointers to messages
		, Cache(CacheManagerPrivate::NumChunks)
	{
		check(CacheManagerPrivate::NumChunks > 0u);

		CreateCache();
	}

	void FAudioInsightsCacheManager::AddMessageToCache(const TSharedPtr<IAudioCachedMessage> Message)
	{
		check(WriteIndex < Cache.Capacity());

		FAudioCachedMessageChunk& Chunk = *Cache[WriteIndex].Get();

		if (Chunk.IsChunkFull())
		{
			// Move to next chunk
			WriteIndex = Cache.GetNextIndex(WriteIndex);

			FAudioCachedMessageChunk& NextChunk = *Cache[WriteIndex].Get();

			// If this new chunk already has data, clear it before we begin writing
			if (NextChunk.HasAnyData())
			{
				StartIndex = Cache.GetNextIndex(WriteIndex);
				NextChunk.ClearChunk();
			}

			NextChunk.AddMessageToChunk(Message);

			OnChunkOverwritten.Broadcast(GetCacheStartTimeStamp());
		}
		else
		{
			Chunk.AddMessageToChunk(Message);
		}
	}

	void FAudioInsightsCacheManager::ClearCache()
	{
		CreateCache();
	}

	float FAudioInsightsCacheManager::GetCacheDuration() const
	{
		return FMath::Max(static_cast<float>(GetCacheEndTimeStamp() - GetCacheStartTimeStamp()), 0.0f);
	}

	double FAudioInsightsCacheManager::GetCacheStartTimeStamp() const
	{
		check(StartIndex < Cache.Capacity());
		check(Cache[StartIndex].IsValid());

		return Cache[StartIndex]->GetChunkTimeRangeStart();
	}

	double FAudioInsightsCacheManager::GetCacheEndTimeStamp() const
	{
		check(WriteIndex < Cache.Capacity());
		check(Cache[WriteIndex].IsValid());

		return Cache[WriteIndex]->GetChunkTimeRangeEnd();
	}

	uint32 FAudioInsightsCacheManager::GetUsedCacheSize() const
	{
		uint32 UsedSpace = 0u;
		for (uint32 Index = 0u; Index < Cache.Capacity(); ++Index)
		{
			UsedSpace += Cache[Index]->GetCurrentChunkSize();
		}

		return UsedSpace;
	}

	uint32 FAudioInsightsCacheManager::GetMaxCacheSize() const
	{
		return CacheManagerPrivate::MaxChunkSize * CacheManagerPrivate::NumChunks;
	}

	uint32 FAudioInsightsCacheManager::GetNumChunks() const
	{
		return CacheManagerPrivate::NumChunks;
	}

	void FAudioInsightsCacheManager::CreateCache()
	{
		for (uint32 Index = 0u; Index < Cache.Capacity(); ++Index)
		{
			Cache[Index] = MakeUnique<FAudioCachedMessageChunk>(Allocator, CacheManagerPrivate::MaxChunkSize);
		}

		WriteIndex = 0u;
		StartIndex = 0u;
	}
} // namespace UE::Audio::Insights
