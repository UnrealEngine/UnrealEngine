// Copyright Epic Games, Inc. All Rights Reserved.

#include "Async/AsyncWork.h"
#include "DerivedDataBackendInterface.h"
#include "DerivedDataCachePrivate.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataValueId.h"
#include "Memory/SharedBuffer.h"
#include "MemoryCacheStore.h"
#include "Stats/Stats.h"
#include "Templates/Invoke.h"

namespace UE::DerivedData
{

/**
 * A cache store that executes non-blocking requests in a dedicated thread pool.
 *
 * Puts can be stored in a memory cache while they are in flight.
 */
class FCacheStoreAsync final : public ICacheEx
{
public:
	FCacheStoreAsync(ICacheStoreOwner& StoreOwner, ICacheEx* InnerCache, IMemoryCacheStore* MemoryCache, bool bDeleteInnerCache);
	~FCacheStoreAsync() final;

	// ICache Interface

	virtual void Put(
		TConstArrayView<FCachePutRequest> Requests,
		IRequestOwner& Owner,
		FOnCachePutComplete&& OnComplete) override
	{
		if (MemoryCache)
		{
			MemoryCache->Put(Requests, Owner, [](auto&&){});
			Execute(Requests, Owner,
				[this, OnComplete = MoveTemp(OnComplete)](FCachePutResponse&& Response)
				{
					MemoryCache->Delete(Response.Record.GetKey(), Response.Name);
					OnComplete(MoveTemp(Response));
				}, &ICache::Put);
		}
		else
		{
			Execute(Requests, Owner, MoveTemp(OnComplete), &ICache::Put);
		}
	}

	virtual void Get(
		TConstArrayView<FCacheGetRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetComplete&& OnComplete) override
	{
		Execute(Requests, Owner, MoveTemp(OnComplete), &ICache::Get);
	}

	virtual void PutValue(
		TConstArrayView<FCachePutValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCachePutValueComplete&& OnComplete) override
	{
		if (MemoryCache)
		{
			MemoryCache->PutValue(Requests, Owner, [](auto&&){});
			Execute(Requests, Owner,
				[this, OnComplete = MoveTemp(OnComplete)](FCachePutValueResponse&& Response)
				{
					MemoryCache->DeleteValue(Response.Key, Response.Name);
					OnComplete(MoveTemp(Response));
				}, &ICache::PutValue);
		}
		else
		{
			Execute(Requests, Owner, MoveTemp(OnComplete), &ICache::PutValue);
		}
	}

	virtual void GetValue(
		TConstArrayView<FCacheGetValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetValueComplete&& OnComplete) override
	{
		Execute(Requests, Owner, MoveTemp(OnComplete), &ICache::GetValue);
	}

	virtual void GetChunks(
		TConstArrayView<FCacheGetChunkRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetChunkComplete&& OnComplete) override
	{
		Execute(Requests, Owner, MoveTemp(OnComplete), &ICache::GetChunks);
	}

	ICacheStoreMaintainer& GetMaintainer() final { return InnerCache->GetMaintainer(); }

	void SetShuttingDown() final { InnerCache->SetShuttingDown(); }
	void WaitForIdle() final { InnerCache->WaitForIdle(); }

	// ICacheEx Interface

	ICacheStoreOwner& GetCacheStoreOwner() final { return InnerCache->GetCacheStoreOwner(); }

private:
	template <typename RequestType, typename OnCompleteType, typename OnExecuteType>
	void Execute(
		TConstArrayView<RequestType> Requests,
		IRequestOwner& Owner,
		OnCompleteType&& OnComplete,
		OnExecuteType&& OnExecute);

	ICacheStoreOwner& StoreOwner;
	ICacheEx* InnerCache;
	IMemoryCacheStore* MemoryCache;
	bool bDeleteInnerCache;
};

FCacheStoreAsync::FCacheStoreAsync(ICacheStoreOwner& InStoreOwner, ICacheEx* InInnerCache, IMemoryCacheStore* InMemoryCache, bool bInDeleteInnerCache)
	: StoreOwner(InStoreOwner)
	, InnerCache(InInnerCache)
	, MemoryCache(InMemoryCache)
	, bDeleteInnerCache(bInDeleteInnerCache)
{
	check(InnerCache);
}

FCacheStoreAsync::~FCacheStoreAsync()
{
	if (bDeleteInnerCache)
	{
		delete InnerCache;
	}
}

template <typename RequestType, typename OnCompleteType, typename OnExecuteType>
void FCacheStoreAsync::Execute(
	const TConstArrayView<RequestType> Requests,
	IRequestOwner& Owner,
	OnCompleteType&& OnComplete,
	OnExecuteType&& OnExecute)
{
	auto ExecuteRequest = [this, OnExecute](TConstArrayView<RequestType> Requests, IRequestOwner& Owner, OnCompleteType&& OnComplete) mutable
	{
		Invoke(OnExecute, *InnerCache, Requests, Owner, [this, OnComplete = MoveTemp(OnComplete)](auto&& Response)
		{
			OnComplete(MoveTemp(Response));
			StoreOwner.AddToAsyncTaskCounter(-1);
		});
	};

	StoreOwner.AddToAsyncTaskCounter(Requests.Num());
	if (Owner.GetPriority() == EPriority::Blocking)
	{
		return ExecuteRequest(Requests, Owner, MoveTemp(OnComplete));
	}

	Private::LaunchTaskInCacheThreadPool(Owner,
		[this,
		&Owner,
		Requests = TArray<RequestType>(Requests),
		OnComplete = MoveTemp(OnComplete),
		ExecuteRequest = MoveTemp(ExecuteRequest)]() mutable
		{
			if (!Owner.IsCanceled())
			{
				ExecuteRequest(Requests, Owner, MoveTemp(OnComplete));
			}
			else
			{
				CompleteWithStatus(Requests, MoveTemp(OnComplete), EStatus::Canceled);
				StoreOwner.AddToAsyncTaskCounter(-Requests.Num());
			}
		});
}

ICacheEx* CreateCacheStoreAsync(ICacheStoreOwner& Owner, ICacheEx* InnerCache, IMemoryCacheStore* MemoryCache, bool bDeleteInnerCache)
{
	return new FCacheStoreAsync(Owner, InnerCache, MemoryCache, bDeleteInnerCache);
}

} // UE::DerivedData
