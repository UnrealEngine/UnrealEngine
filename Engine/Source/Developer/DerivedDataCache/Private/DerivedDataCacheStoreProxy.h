// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DerivedDataCacheStore.h"
#include "Templates/UniquePtr.h"

namespace UE::DerivedData
{

/**
 * Base class for cache store proxies.
 *
 * A cache store proxy is a cache store that modifies the behavior of another cache store.
 * Use a derived class as the owner when constructing the inner cache store.
 */
class FCacheStoreProxy : public ICacheStore, public ICacheStoreOwner
{
public:
	explicit FCacheStoreProxy(ICacheStoreOwner& InOuterOwner)
		: OuterOwner(InOuterOwner)
	{
	}

	FCacheStoreIndex Add(const FSharedString& Name, ICacheStore* CacheStore, ECacheStoreFlags Flags) override
	{
		check(!InnerStore);
		InnerStore.Reset(CacheStore);
		InnerStoreName = Name;
		return OuterOwner.Add(Name, this, Flags);
	}

	void SetFlags(FCacheStoreIndex StoreIndex, ECacheStoreFlags Flags) override
	{
		OuterOwner.SetFlags(StoreIndex, Flags);
	}

	FCacheStoreFlagMasks GetFlags() const override
	{
		return OuterOwner.GetFlags();
	}

	void AddMaintainer(ICacheStoreMaintainer* Maintainer) override
	{
		OuterOwner.AddMaintainer(Maintainer);
	}

	void RemoveMaintainer(ICacheStoreMaintainer* Maintainer) override
	{
		OuterOwner.RemoveMaintainer(Maintainer);
	}

	int32 AddToAsyncTaskCounter(int32 Value) override
	{
		return OuterOwner.AddToAsyncTaskCounter(Value);
	}

	ICacheStoreStats& GetStoreStats(FCacheStoreIndex StoreIndex) override
	{
		return OuterOwner.GetStoreStats(StoreIndex);
	}

	const FCacheStats& GetCacheStats() const override
	{
		return OuterOwner.GetCacheStats();
	}

	bool IsShuttingDown() const override
	{
		return OuterOwner.IsShuttingDown();
	}

	void SetShuttingDown() override
	{
		OuterOwner.SetShuttingDown();
	}

	void WaitForIdle() override
	{
		OuterOwner.WaitForIdle();
	}

	FCacheRequest& GetRequest(FCacheRequestIndex Index) override
	{
		return OuterOwner.GetRequest(Index);
	}

	bool TryStart(FCacheStoreIndex StoreIndex, FCacheRequestIndex RequestIndex) override
	{
		return OuterOwner.TryStart(StoreIndex, RequestIndex);
	}

	bool TryRecoverValueData(FCacheStoreIndex StoreIndex, FCacheRequestIndex RequestIndex, FCacheStoreRequestStats&& Stats) override
	{
		return OuterOwner.TryRecoverValueData(StoreIndex, RequestIndex, MoveTemp(Stats));
	}

	void Complete(FCacheStoreIndex StoreIndex, FCacheRequestIndex RequestIndex, EStatus Status, FCacheStoreRequestStats&& Stats) override
	{
		OuterOwner.Complete(StoreIndex, RequestIndex, Status, MoveTemp(Stats));
	}

	void PostOwnerWaitForIdle() override
	{
		check(InnerStore);
		InnerStore->PostOwnerWaitForIdle();
	}

	ICacheStoreOwner& GetOwner() const override
	{
		return GetInnerStore()->GetOwner();
	}

	FCacheStoreIndex GetIndex() const override
	{
		return GetInnerStore()->GetIndex();
	}

protected:
	ICacheStore* GetInnerStore() const
	{
		check(InnerStore);
		return InnerStore.Get();
	}

	const FSharedString& GetInnerStoreName() const
	{
		check(InnerStore);
		return InnerStoreName;
	}

	void DestroyInnerStore()
	{
		InnerStore.Reset();
		InnerStoreName.Reset();
	}

private:
	ICacheStoreOwner& OuterOwner;
	TUniquePtr<ICacheStore> InnerStore;
	FSharedString InnerStoreName;
};

} // UE::DerivedData
