// Copyright Epic Games, Inc. All Rights Reserved.
#include "Cache/AudioInsightsCacheManager.h"

#include "AudioInsightsModule.h"
#if !WITH_EDITOR
#include "AudioInsightsComponent.h"
#include "Insights/IInsightsManager.h"
#include "Insights/IUnrealInsightsModule.h"
#endif // !WITH_EDITOR

namespace UE::Audio::Insights
{
	namespace CacheManagerPrivate
	{
		constexpr uint32 MaxChunkSize = 1 << 20; // 1mB
		constexpr uint32 NumChunks = 32u; // 32 mB total
	}

	FAudioInsightsCacheManager::FAudioInsightsCacheManager()
		: Allocator(8 << 20) // 8mB for storage of pointers to messages
	{
		check(CacheManagerPrivate::NumChunks > 0u);

		CreateCache();

		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("FAudioInsightsCacheManager::ProcessPendingMessages"), 0.0f, [this](float DeltaTime)
		{
			ProcessPendingMessages(DeltaTime);
			return true;
		});
	}

	FAudioInsightsCacheManager::~FAudioInsightsCacheManager()
	{
		FTSTicker::RemoveTicker(TickerHandle);
	}

	void FAudioInsightsCacheManager::AddMessageToCache(TSharedPtr<IAudioCachedMessage> Message)
	{
		if (Message.IsValid())
		{
			NewMessageQueue.Enqueue(MoveTemp(Message));
		}
	}

	void FAudioInsightsCacheManager::ClearCache()
	{
		NewMessageQueue.DequeueAll();

		CreateCache();
	}

	float FAudioInsightsCacheManager::GetCacheDuration() const
	{
		return FMath::Max(static_cast<float>(GetCacheEndTimeStamp() - GetCacheStartTimeStamp()), 0.0f);
	}

	double FAudioInsightsCacheManager::GetCacheStartTimeStamp() const
	{
		check(StartIndex < Cache.Capacity());

		return Cache[StartIndex].GetChunkTimeRangeStart();
	}

	double FAudioInsightsCacheManager::GetCacheEndTimeStamp() const
	{
		check(WriteIndex < Cache.Capacity());

		return Cache[WriteIndex].GetChunkTimeRangeEnd();
	}

	uint32 FAudioInsightsCacheManager::GetUsedCacheSize() const
	{
		uint32 UsedSpace = 0u;
		for (uint32 Index = 0u; Index < Cache.Capacity(); ++Index)
		{
			UsedSpace += Cache[Index].GetCurrentChunkSize();
		}

		return UsedSpace;
	}

	uint32 FAudioInsightsCacheManager::GetMaxCacheSize() const
	{
		return CacheManagerPrivate::MaxChunkSize * GetNumChunks();
	}

	uint32 FAudioInsightsCacheManager::GetNumChunks() const
	{
		return Cache.Capacity();
	}

	uint32 FAudioInsightsCacheManager::GetNumUsedChunks() const
	{
		uint32 NumUsedChunks = 0u;
		for (uint32 Index = 0u; Index < Cache.Capacity(); ++Index)
		{
			if (Cache[Index].HasAnyData())
			{
				++NumUsedChunks;
			}
		}

		return NumUsedChunks;
	}

	TOptional<uint32> FAudioInsightsCacheManager::TryGetNumChunksFromStartForTimestamp(const double Timestamp) const
	{
		uint32 ReadIndex = StartIndex;
		for (uint32 Index = 0u; Index < Cache.Capacity(); ++Index)
		{
			if (Cache[ReadIndex].TimestampIsInChunkRange(Timestamp))
			{
				return Index;
			}
			else
			{
				ReadIndex = Cache.GetNextIndex(ReadIndex);
				if (ReadIndex >= Cache.Capacity())
				{
					break;
				}
			}
		}

		return TOptional<uint32>();
	}

	const FAudioCachedMessageChunk* const FAudioInsightsCacheManager::GetChunk(const uint32 NumChunksFromStart) const
	{
		ensure(NumChunksFromStart < Cache.Capacity());
		if (NumChunksFromStart >= Cache.Capacity())
		{
			return nullptr;
		}

		uint32 ReadIndex = StartIndex;
		for (uint32 Index = 0u; Index < NumChunksFromStart; ++Index)
		{
			ReadIndex = Cache.GetNextIndex(ReadIndex);
		}

		if (ReadIndex >= Cache.Capacity())
		{
			return nullptr;
		}

		if (!Cache[ReadIndex].HasAnyData())
		{
			return nullptr;
		}

		return &Cache[ReadIndex];
	}

	void FAudioInsightsCacheManager::CreateCache()
	{
		Cache.ResetCache(Allocator);

		WriteIndex = 0u;
		StartIndex = 0u;
	}

	void FAudioInsightsCacheManager::ProcessPendingMessages(float DeltaTime)
	{
		check(WriteIndex < Cache.Capacity());

		FAudioCachedMessageChunk* Chunk = &Cache[WriteIndex];

		const TArray<TSharedPtr<IAudioCachedMessage>> NewMessages = NewMessageQueue.DequeueAll();
		for (const TSharedPtr<IAudioCachedMessage>& Message : NewMessages)
		{
			if (Chunk->IsChunkFull())
			{
#if WITH_EDITOR
				// Move to next chunk
				WriteIndex = Cache.GetNextIndex(WriteIndex);
#else
				const uint32 NextWriteIndex = Cache.GetNextIndex(WriteIndex);

				// If our cache is not limited, we may need to reserve more chunks
				if (NextWriteIndex >= Cache.Capacity())
				{
					Cache.ReserveNewChunks(Allocator, CacheManagerPrivate::NumChunks);
				}

				WriteIndex = NextWriteIndex;
#endif // WITH_EDITOR

				Chunk = &Cache[WriteIndex];

				// If this new chunk already has data, clear it before we begin writing
				if (Chunk->HasAnyData())
				{
					StartIndex = Cache.GetNextIndex(WriteIndex);
					Chunk->ClearChunk();
				}

				Chunk->AddMessageToChunk(Message);

				OnChunkOverwritten.Broadcast(GetCacheStartTimeStamp());
			}
			else
			{
				Chunk->AddMessageToChunk(Message);
			}
		}
	}

	FAudioInsightsCache::FAudioInsightsCache()
#if WITH_EDITOR
		: EditorCache(CacheManagerPrivate::NumChunks)
#endif // WITH_EDITOR
	{
#if !WITH_EDITOR
		IUnrealInsightsModule& UnrealInsightsModule = FModuleManager::LoadModuleChecked<IUnrealInsightsModule>("TraceInsights");
		if (UnrealInsightsModule.GetAnalysisSession().IsValid())
		{
			InitCacheIsLimited();
		}
		else
		{
			// The session isn't ready yet - request a notification when it goes live
			TSharedPtr<::Insights::IInsightsManager> InsightsManager = UnrealInsightsModule.GetInsightsManager();
			if (InsightsManager.IsValid())
			{
				InsightsManager->GetSessionChangedEvent().AddRaw(this, &FAudioInsightsCache::OnSessionChangedEvent);
			}
		}
#endif // !WITH_EDITOR
	}

	FAudioInsightsCache::~FAudioInsightsCache()
	{
#if !WITH_EDITOR
		if (IUnrealInsightsModule* UnrealInsightsModule = FModuleManager::GetModulePtr<IUnrealInsightsModule>("TraceInsights"))
		{
			TSharedPtr<::Insights::IInsightsManager> InsightsManager = UnrealInsightsModule->GetInsightsManager();
			if (InsightsManager.IsValid())
			{
				InsightsManager->GetSessionChangedEvent().RemoveAll(this);
			}
		}
#endif // !WITH_EDITOR
	}

	void FAudioInsightsCache::ResetCache(TraceServices::FSlabAllocator& Allocator)
	{
#if !WITH_EDITOR
		StandaloneCache.Empty();
#endif // !WITH_EDITOR

		ReserveNewChunks(Allocator, CacheManagerPrivate::NumChunks);
	}

	void FAudioInsightsCache::ReserveNewChunks(TraceServices::FSlabAllocator& Allocator, const uint32 NumToReserve)
	{
#if !WITH_EDITOR
		StandaloneCache.Reserve(StandaloneCache.Num() + NumToReserve);
#endif // !WITH_EDITOR

		for (uint32 Index = 0u; Index < NumToReserve; ++Index)
		{
#if WITH_EDITOR
			EditorCache[Index] = MakeUnique<FAudioCachedMessageChunk>(Allocator, CacheManagerPrivate::MaxChunkSize);
#else
			StandaloneCache.Add(MakeUnique<FAudioCachedMessageChunk>(Allocator, CacheManagerPrivate::MaxChunkSize));
#endif // WITH_EDITOR
		}
	}

	uint32 FAudioInsightsCache::Capacity() const
	{
#if WITH_EDITOR
		return EditorCache.Capacity();
#else
		return static_cast<uint32>(StandaloneCache.Num());
#endif // WITH_EDITOR
	}

	uint32 FAudioInsightsCache::GetNextIndex(uint32 ReadIndex) const
	{
#if WITH_EDITOR
		return EditorCache.GetNextIndex(ReadIndex);
#else
		if (bLimitStandaloneCacheSize)
		{
			ReadIndex++;
			if (ReadIndex >= Capacity())
			{
				ReadIndex = 0u;
			}
		}
		else
		{
			ReadIndex++;
		}

		return ReadIndex;
#endif // WITH_EDITOR
	}

	uint32 FAudioInsightsCache::GetPreviousIndex(uint32 ReadIndex) const
	{
#if WITH_EDITOR
		return EditorCache.GetPreviousIndex(ReadIndex);
#else
		if (ReadIndex > 0u)
		{
			ReadIndex--;
		}
		else if (bLimitStandaloneCacheSize)
		{
			ReadIndex = Capacity() - 1u;
		}
		else
		{
			ReadIndex = INDEX_NONE;
		}

		return ReadIndex;
#endif // WITH_EDITOR
	}

#if !WITH_EDITOR
	void FAudioInsightsCache::InitCacheIsLimited()
	{
		FAudioInsightsModule& AudioInsightsModule = FAudioInsightsModule::GetChecked();
		const TSharedPtr<FAudioInsightsComponent> AudioInsightsComponent = AudioInsightsModule.GetAudioInsightsComponent();
		if (AudioInsightsComponent.IsValid() && AudioInsightsComponent->GetIsLiveSession())
		{
			bLimitStandaloneCacheSize = true;
		}
	}

	void FAudioInsightsCache::OnSessionChangedEvent()
	{
		InitCacheIsLimited();

		IUnrealInsightsModule& UnrealInsightsModule = FModuleManager::LoadModuleChecked<IUnrealInsightsModule>("TraceInsights");
		TSharedPtr<::Insights::IInsightsManager> InsightsManager = UnrealInsightsModule.GetInsightsManager();
		if (InsightsManager.IsValid())
		{
			InsightsManager->GetSessionChangedEvent().RemoveAll(this);
		}
	}
#endif // !WITH_EDITOR
} // namespace UE::Audio::Insights
