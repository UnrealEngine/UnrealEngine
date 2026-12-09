// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayerEntityCache.h"
#include "Player/PlayerSessionServices.h"
#include "Containers/LruCache.h"

namespace Electra
{

class FPlayerEntityCache : public IPlayerEntityCache
{
public:
	FPlayerEntityCache(IPlayerSessionServices* SessionServices);
	virtual ~FPlayerEntityCache();

	virtual void HandleEntityExpiration() override;
	virtual void SetRecentResponseHeaders(EEntityType InForEntity, const FString& InURL, uint64 InAdaptationSetCacheValue, const TArray<FMediaHTTPHeader>& InResponseHeaders) override;
	virtual void GetRecentResponseHeaders(FString& OutURL, TArray<FMediaHTTPHeader>& OutResponseHeaders, EEntityType InForEntity, uint64 InAdaptationSetCacheValue) const override;
	virtual void CacheEntity(const FCacheItem& EntityToAdd) override;
	virtual bool GetCachedEntity(FCacheItem& OutCachedEntity, const FString& URL, const FString& Range) override;

private:
	struct FEntityResponse
	{
		FString URL;
		TArray<FMediaHTTPHeader> Headers;
	};

	static const uint32 kMaxCacheEntries = 256;
	static const uint32 kMaxAdaptationCacheEntries = 64;

	IPlayerSessionServices* SessionServices;

	mutable FCriticalSection Lock;
	TLruCache<FString, FCacheItem> 	Cache;
	TMap<EEntityType, TMap<uint64, FEntityResponse>> RecentResponseHeaders;
	TArray<uint64> AdaptationCacheValues;
};

/***************************************************************************************************************************************************/
/***************************************************************************************************************************************************/
/***************************************************************************************************************************************************/

TSharedPtrTS<IPlayerEntityCache> IPlayerEntityCache::Create(IPlayerSessionServices* SessionServices)
{
	return MakeSharedTS<FPlayerEntityCache>(SessionServices);
}

/***************************************************************************************************************************************************/
/***************************************************************************************************************************************************/
/***************************************************************************************************************************************************/

FPlayerEntityCache::FPlayerEntityCache(IPlayerSessionServices* InSessionServices)
	: SessionServices(InSessionServices)
	, Cache(kMaxCacheEntries)
{
	AdaptationCacheValues.Reserve(kMaxAdaptationCacheEntries);
}

FPlayerEntityCache::~FPlayerEntityCache()
{
	FScopeLock ScopeLock(&Lock);
	Cache.Empty();
	RecentResponseHeaders.Empty();
	AdaptationCacheValues.Empty();
}


void FPlayerEntityCache::HandleEntityExpiration()
{
}

void FPlayerEntityCache::SetRecentResponseHeaders(EEntityType InForEntity, const FString& InURL, uint64 InAdaptationSetCacheValue, const TArray<FMediaHTTPHeader>& InResponseHeaders)
{
	FScopeLock ScopeLock(&Lock);
	TMap<uint64, FEntityResponse>& m(RecentResponseHeaders.FindOrAdd(InForEntity));
	// The adaptation set cache value is only important for segments right now.
	// The value shouldn't be non zero for other types, but we force it to zero just in case.
	if (InForEntity != IPlayerEntityCache::EEntityType::InitSegment && InForEntity != IPlayerEntityCache::EEntityType::Segment)
	{
		InAdaptationSetCacheValue = 0;
	}
	if (InAdaptationSetCacheValue != 0)
	{
		// Remove the magic value
		AdaptationCacheValues.Remove(InAdaptationSetCacheValue);
		// and re-insert it at the front to realize a very simple LRU.
		AdaptationCacheValues.Insert(InAdaptationSetCacheValue, 0);
		// If there are too many entries now, remove the oldest one.
		if (AdaptationCacheValues.Num() > kMaxAdaptationCacheEntries)
		{
			const uint64 OldestValue = AdaptationCacheValues.Pop();
			for(auto& It : RecentResponseHeaders)
			{
				It.Value.Remove(OldestValue);
			}
		}
	}
	m.Emplace(InAdaptationSetCacheValue, FEntityResponse({InURL, InResponseHeaders}));
}

void FPlayerEntityCache::GetRecentResponseHeaders(FString& OutURL, TArray<FMediaHTTPHeader>& OutResponseHeaders, EEntityType InForEntity, uint64 InAdaptationSetCacheValue) const
{
	OutURL.Empty();
	OutResponseHeaders.Empty();
	FScopeLock ScopeLock(&Lock);
	if (RecentResponseHeaders.Contains(InForEntity))
	{
		// See above.
		if (InForEntity != IPlayerEntityCache::EEntityType::InitSegment && InForEntity != IPlayerEntityCache::EEntityType::Segment)
		{
			InAdaptationSetCacheValue = 0;
		}
		const TMap<uint64, FEntityResponse>* m = RecentResponseHeaders.Find(InForEntity);
		if (const FEntityResponse* r = m ? m->Find(InAdaptationSetCacheValue) : nullptr)
		{
			OutURL = r->URL;
			OutResponseHeaders = r->Headers;
		}
	}
}

void FPlayerEntityCache::CacheEntity(const FCacheItem& EntityToAdd)
{
	FString CachedURL = EntityToAdd.Range + EntityToAdd.URL;
	FScopeLock ScopeLock(&Lock);
	Cache.Remove(CachedURL);
	Cache.Add(CachedURL, EntityToAdd);
}

bool FPlayerEntityCache::GetCachedEntity(FCacheItem& OutCachedEntity, const FString& URL, const FString& Range)
{
	FString CachedURL = Range + URL;
	FScopeLock ScopeLock(&Lock);
	const FCacheItem* Item = Cache.FindAndTouch(CachedURL);
	if (Item)
	{
		OutCachedEntity = *Item;
		return true;
	}
	return false;
}




} // namespace Electra

