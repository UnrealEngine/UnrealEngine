// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataCache.h"

#include "Algo/AllOf.h"
#include "Algo/Find.h"
#include "Async/Mutex.h"
#include "Async/SharedLock.h"
#include "Async/SharedMutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/SharedString.h"
#include "DerivedDataCacheKeyFilter.h"
#include "DerivedDataCacheMaintainer.h"
#include "DerivedDataCacheMethod.h"
#include "DerivedDataCacheReplay.h"
#include "DerivedDataCacheStats.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataCacheUsageStats.h"
#include "DerivedDataPrivate.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Logging/StructuredLog.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/PathViews.h"
#include "Misc/ReverseIterate.h"

#include <atomic>

namespace UE::DerivedData
{

class FCache final : public ICacheEx, public ICacheStoreOwner, public ICacheStoreMaintainer
{
public:
	FCache() = default;
	~FCache() final;

	FCache(const FCache&) = delete;
	FCache& operator=(const FCache&) = delete;

	// ICache Interface

	void Put(
		TConstArrayView<FCachePutRequest> Requests,
		IRequestOwner& Owner,
		FOnCachePutComplete&& OnComplete) final;

	void Get(
		TConstArrayView<FCacheGetRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetComplete&& OnComplete) final;

	void PutValue(
		TConstArrayView<FCachePutValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCachePutValueComplete&& OnComplete) final;

	void GetValue(
		TConstArrayView<FCacheGetValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetValueComplete&& OnComplete) final;

	void GetChunks(
		TConstArrayView<FCacheGetChunkRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetChunkComplete&& OnComplete) final;

	ICacheStoreMaintainer& GetMaintainer() final { return *this; }

	// ICacheEx Interface

	ICacheStoreOwner& GetCacheStoreOwner() final { return *this; }

	void StartReplay(
		TNotNull<TUniquePtr<ICacheReplayWriter>> Writer,
		const FCacheKeyFilter& KeyFilter,
		const FCacheMethodFilter& MethodFilter) final;
	TNotNull<TUniquePtr<ICacheReplayWriter>> StopReplay() final;

	void Verify(const FCacheKeyFilter& Filter, ECacheVerifyPolicy Policy, FStringView DumpDirectory) final;
	void GatherVerifyStats(FDerivedDataCacheVerificationStats& OutStats) const final;

	// ICacheStoreOwner Interface

	FCacheStoreIndex Add(const FSharedString& Name, ICacheStore* CacheStore, ECacheStoreFlags Flags) final;
	void SetFlags(FCacheStoreIndex StoreIndex, ECacheStoreFlags Flags) final;
	ECacheStoreFlags GetFlags(FCacheStoreIndex StoreIndex) const final;
	bool HasAllFlags(ECacheStoreFlags Flags) const final;
	void UpdateNodeFlags(uint32 OriginalEpoch);

	void AddMaintainer(ICacheStoreMaintainer* Maintainer) final;
	void RemoveMaintainer(ICacheStoreMaintainer* Maintainer) final;

	int32 AddToAsyncTaskCounter(int32 Value) final { return AsyncTaskCounter.fetch_add(Value); }

	ICacheStoreStats* CreateStats(FCacheStoreIndex StoreIndex, ECacheStoreFlags Flags, FStringView Type, FStringView Name, FStringView Path) final;
	void DestroyStats(FCacheStoreIndex StoreIndex, ICacheStoreStats* Stats) final;

	const FCacheStats& GetCacheStats() const final { return CacheStats; }

	bool IsShuttingDown() const final { return bShuttingDown.load(std::memory_order_relaxed); }
	void SetShuttingDown() final { bShuttingDown.store(true, std::memory_order_relaxed); }
	void WaitForIdle() final;

	// ICacheStoreMaintainer Interface

	bool IsIdle() const final;
	void BoostPriority() final;

private:
	// Graph

	enum class ECacheStoreNodeFlags : uint32;
	FRIEND_ENUM_CLASS_FLAGS(ECacheStoreNodeFlags);

	struct FCacheStoreNode
	{
		FSharedString Name;
		ICacheStore* Store = nullptr;
		std::atomic<ECacheStoreFlags> Flags{};
		std::atomic<ECacheStoreNodeFlags> NodeFlags{};
		TArray<FCacheStoreStats*> Stats;
		mutable FSharedMutex StatsMutex;
	};

	TArray<FCacheStoreNode, TInlineAllocator<8>> Nodes;
	std::atomic<ECacheStoreFlags> CombinedFlags{};
	std::atomic<ECacheStoreNodeFlags> CombinedNodeFlags{};
	std::atomic<uint32> FlagsEpoch = 0;

	// Shut Down / Wait

	std::atomic<int32> AsyncTaskCounter = 0;
	std::atomic<bool> bShuttingDown = false;

	// Replay

	TUniquePtr<ICacheReplayWriter> ReplayWriter;
	FCacheKeyFilter ReplayKeyFilter;
	FCacheMethodFilter ReplayMethodFilter;
	std::atomic<uint32> ReplayEpoch = 0;
	mutable FSharedMutex ReplayMutex;

	// Verify

	FCacheKeyFilter VerifyKeyFilter;
	FSharedString VerifyDumpDirectory;

	TMap<FCacheBucket, FDerivedDataCacheVerificationStat> VerifyStats;
	TSet<FCacheKey> VerifyTestedKeys;

	mutable FSharedMutex VerifyMutex;
	mutable FMutex VerifyStatsMutex;
	FMutex VerifyTestedMutex;

	bool bVerifyPutOnError = false;
	bool bVerifyWarnIfMissing = false;
	bool bVerifyErrorIfDiffers = false;

	// Stats

	FCacheStats CacheStats;

	// Maintainer

	TArray<ICacheStoreMaintainer*> Maintainers;
	mutable FSharedMutex MaintainerMutex;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

enum class FCache::ECacheStoreNodeFlags : uint32
{
	None                    = 0,

	/** This node is preceded by a node that has the Store and Local flags. */
	HasStoreLocalNode       = 1 << 0,
	/** This node is preceded by a node that has the Store and Remote flags. */
	HasStoreRemoteNode      = 1 << 1,

	/** This node is followed by a node that has the Query and Local flags. */
	HasQueryLocalNode       = 1 << 2,
	/** This node is followed by a node that has the Query and Remote flags. */
	HasQueryRemoteNode      = 1 << 3,
};

ENUM_CLASS_FLAGS(FCache::ECacheStoreNodeFlags);

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCache::~FCache()
{
	// Delete nodes separately before Nodes is destroyed because destroying stats depends on it.
	for (FCacheStoreNode& Node : ReverseIterate(Nodes))
	{
		delete Node.Store;
		UE_CLOGFMT(!Node.Stats.IsEmpty(), LogDerivedDataCache, Fatal,
			"Leaked stats for {Type} cache store '{Name}' with path '{Path}'.",
			Node.Stats[0]->Type, Node.Stats[0]->Name, Node.Stats[0]->Path);
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Public Cache API
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FCache::Put(
	TConstArrayView<FCachePutRequest> Requests,
	IRequestOwner& Owner,
	FOnCachePutComplete&& OnComplete)
{
	CompleteWithStatus(Requests, OnComplete ? MoveTemp(OnComplete) : [](auto&&) {}, EStatus::Error);
}

void FCache::Get(
	TConstArrayView<FCacheGetRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheGetComplete&& OnComplete)
{
	CompleteWithStatus(Requests, OnComplete ? MoveTemp(OnComplete) : [](auto&&) {}, EStatus::Error);
}

void FCache::PutValue(
	TConstArrayView<FCachePutValueRequest> Requests,
	IRequestOwner& Owner,
	FOnCachePutValueComplete&& OnComplete)
{
	CompleteWithStatus(Requests, OnComplete ? MoveTemp(OnComplete) : [](auto&&) {}, EStatus::Error);
}

void FCache::GetValue(
	TConstArrayView<FCacheGetValueRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheGetValueComplete&& OnComplete)
{
	CompleteWithStatus(Requests, OnComplete ? MoveTemp(OnComplete) : [](auto&&) {}, EStatus::Error);
}

void FCache::GetChunks(
	TConstArrayView<FCacheGetChunkRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheGetChunkComplete&& OnComplete)
{
	CompleteWithStatus(Requests, OnComplete ? MoveTemp(OnComplete) : [](auto&&) {}, EStatus::Error);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Graph API
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCacheStoreIndex FCache::Add(const FSharedString& Name, ICacheStore* CacheStore, ECacheStoreFlags Flags)
{
	checkf(!Algo::FindBy(Nodes, CacheStore, &FCacheStoreNode::Store),
		TEXT("Attempting to add a cache store that was previously registered to the cache."));
	FCacheStoreIndex Index{(uint32)Nodes.Emplace(Name, CacheStore, Flags, ECacheStoreNodeFlags::None)};
	UpdateNodeFlags(FlagsEpoch.fetch_add(1, std::memory_order_acq_rel) + 1);
	return Index;
}

void FCache::SetFlags(FCacheStoreIndex StoreIndex, ECacheStoreFlags Flags)
{
	checkf(Nodes.IsValidIndex(StoreIndex.Index), TEXT("Attempting to set flags on a cache store that is not registered to the cache."));
	Nodes[StoreIndex.Index].Flags.store(Flags, std::memory_order_relaxed);
	UpdateNodeFlags(FlagsEpoch.fetch_add(1, std::memory_order_acq_rel) + 1);
}

ECacheStoreFlags FCache::GetFlags(FCacheStoreIndex StoreIndex) const
{
	checkf(Nodes.IsValidIndex(StoreIndex.Index), TEXT("Attempting to get flags on a cache store that is not registered to the cache."));
	return Nodes[StoreIndex.Index].Flags.load(std::memory_order_relaxed);
}

bool FCache::HasAllFlags(ECacheStoreFlags Flags) const
{
	return EnumHasAllFlags(CombinedFlags.load(std::memory_order_relaxed), Flags);
}

void FCache::UpdateNodeFlags(uint32 OriginalEpoch)
{
	ECacheStoreFlags OriginalCombinedFlags = CombinedFlags.load(std::memory_order_relaxed);
	ECacheStoreNodeFlags OriginalCombinedNodeFlags = CombinedNodeFlags.load(std::memory_order_relaxed);

	const auto ReplaceFlags = [](std::atomic<ECacheStoreNodeFlags>& TargetFlags, ECacheStoreNodeFlags SourceFlags, ECacheStoreNodeFlags Mask)
	{
		ECacheStoreNodeFlags Flags = TargetFlags.load(std::memory_order_relaxed);
		while (!TargetFlags.compare_exchange_weak(Flags, (Flags & ~Mask) | (SourceFlags & Mask), std::memory_order_relaxed));
	};

	ECacheStoreFlags NextCombinedFlags = ECacheStoreFlags::None;

	ECacheStoreNodeFlags StoreFlags = ECacheStoreNodeFlags::None;
	for (FCacheStoreNode& Node : Nodes)
	{
		ReplaceFlags(Node.NodeFlags, StoreFlags, ECacheStoreNodeFlags::HasStoreLocalNode | ECacheStoreNodeFlags::HasStoreRemoteNode);

		const ECacheStoreFlags Flags = Node.Flags.load(std::memory_order_relaxed);
		if (EnumHasAllFlags(Flags, ECacheStoreFlags::Store | ECacheStoreFlags::Local))
		{
			StoreFlags |= ECacheStoreNodeFlags::HasStoreLocalNode;
		}
		if (EnumHasAllFlags(Flags, ECacheStoreFlags::Store | ECacheStoreFlags::Remote))
		{
			StoreFlags |= ECacheStoreNodeFlags::HasStoreRemoteNode;
		}
		NextCombinedFlags |= Flags;
	}

	ECacheStoreNodeFlags QueryFlags = ECacheStoreNodeFlags::None;
	for (FCacheStoreNode& Node : ReverseIterate(Nodes))
	{
		ReplaceFlags(Node.NodeFlags, QueryFlags, ECacheStoreNodeFlags::HasQueryLocalNode | ECacheStoreNodeFlags::HasQueryRemoteNode);

		const ECacheStoreFlags Flags = Node.Flags.load(std::memory_order_relaxed);
		if (EnumHasAllFlags(Flags, ECacheStoreFlags::Query | ECacheStoreFlags::Local))
		{
			QueryFlags |= ECacheStoreNodeFlags::HasQueryLocalNode;
		}
		if (EnumHasAllFlags(Flags, ECacheStoreFlags::Query | ECacheStoreFlags::Remote))
		{
			QueryFlags |= ECacheStoreNodeFlags::HasQueryRemoteNode;
		}
	}

	CombinedFlags.compare_exchange_strong(OriginalCombinedFlags, NextCombinedFlags, std::memory_order_relaxed);
	CombinedNodeFlags.compare_exchange_strong(OriginalCombinedNodeFlags, StoreFlags | QueryFlags, std::memory_order_relaxed);

	if (const uint32 CurrentEpoch = FlagsEpoch.load(std::memory_order_acquire); CurrentEpoch != OriginalEpoch)
	{
		UpdateNodeFlags(CurrentEpoch);
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Wait API
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FCache::WaitForIdle()
{
	const double StartTime = FPlatformTime::Seconds();
	double LastPrint = StartTime;
	while (const int32 Counter = AsyncTaskCounter.load(std::memory_order_relaxed))
	{
		check(Counter > 0);
		FPlatformProcess::Sleep(0.1f);
		const double CurrentTime = FPlatformTime::Seconds();
		if (CurrentTime - LastPrint > 5.0)
		{
			UE_LOGFMT(LogDerivedDataCache, Log, "Waited {WaitTime}s for Derived Data Dache to finish {TaskCount} tasks...",
				int32(CurrentTime - StartTime), Counter);
			LastPrint = CurrentTime;
		}
	}

	for (FCacheStoreNode& Node : Nodes)
	{
		Node.Store->PostOwnerWaitForIdle();
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Replay API
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FCache::StartReplay(
	TNotNull<TUniquePtr<ICacheReplayWriter>> Writer,
	const FCacheKeyFilter& KeyFilter,
	const FCacheMethodFilter& MethodFilter)
{
	TUniqueLock Lock(ReplayMutex);
	checkf(!ReplayWriter, TEXT("StartReplay called while a replay writer is already active."));
	ReplayWriter = MoveTemp(Writer);
	ReplayKeyFilter = KeyFilter;
	ReplayMethodFilter = MethodFilter;
	ReplayEpoch.fetch_add(1, std::memory_order_release);
}

TNotNull<TUniquePtr<ICacheReplayWriter>> FCache::StopReplay()
{
	TUniqueLock Lock(ReplayMutex);
	checkf(ReplayWriter, TEXT("StopReplay called while no replay writer is active."));
	ReplayEpoch.fetch_add(1, std::memory_order_release);
	ReplayKeyFilter = {};
	ReplayMethodFilter = {};
	return MoveTemp(ReplayWriter);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Verify API
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FCache::Verify(const FCacheKeyFilter& Filter, ECacheVerifyPolicy Policy, FStringView DumpDirectory)
{
	TUniqueLock Lock(VerifyMutex);
	{
		TUniqueLock TestedLock(VerifyTestedMutex);
		VerifyTestedKeys.Reset();
	}

	VerifyKeyFilter = Filter;
	if (!Filter)
	{
		VerifyDumpDirectory.Reset();
		bVerifyPutOnError = false;
		bVerifyWarnIfMissing = false;
		bVerifyErrorIfDiffers = false;
		return;
	}

	if (!DumpDirectory.IsEmpty())
	{
		TStringBuilder<256> DumpDirectoryWithSeparator;
		FPathViews::Append(DumpDirectoryWithSeparator, DumpDirectory, TEXTVIEW(""));
		VerifyDumpDirectory = DumpDirectoryWithSeparator;
	}

	bVerifyPutOnError = EnumHasAnyFlags(Policy, ECacheVerifyPolicy::OverwriteIfDiffers);
	bVerifyWarnIfMissing = EnumHasAnyFlags(Policy, ECacheVerifyPolicy::WarnIfMissing);
	bVerifyErrorIfDiffers = EnumHasAnyFlags(Policy, ECacheVerifyPolicy::ErrorIfDiffers);

	if (!VerifyDumpDirectory.IsEmpty() && !GetMultiprocessId())
	{
		IFileManager::Get().DeleteDirectory(*VerifyDumpDirectory, /*bRequireExists*/ false, /*bTree*/ true);
	}
}

void FCache::GatherVerifyStats(FDerivedDataCacheVerificationStats& OutStats) const
{
	TUniqueLock VerifyStatsLock(VerifyStatsMutex);
	for (const TPair<FCacheBucket, FDerivedDataCacheVerificationStat>& Entry : VerifyStats)
	{
		TStringBuilder<64> BucketName;
		Entry.Key.ToDisplayName(BucketName);
		FDerivedDataCacheVerificationStat* StatToRecord = Algo::FindBy(OutStats.Entries, BucketName.ToView(), &FDerivedDataCacheVerificationStat::BucketName);
		if (StatToRecord != nullptr)
		{
			*StatToRecord += Entry.Value;
		}
		else
		{
			FDerivedDataCacheVerificationStat& NewEntry = OutStats.Entries.Emplace_GetRef(Entry.Value);
			NewEntry.BucketName = BucketName;
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Stats API
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

ICacheStoreStats* FCache::CreateStats(FCacheStoreIndex StoreIndex, ECacheStoreFlags Flags, FStringView Type, FStringView Name, FStringView Path)
{
	checkf(Nodes.IsValidIndex(StoreIndex.Index), TEXT("Attempting to create stats for a cache store that is not registered to the cache."));
	FCacheStoreNode& Node = Nodes[StoreIndex.Index];
	FCacheStoreStats* StoreStats = new FCacheStoreStats(CacheStats, Flags, Type, Name, Path);
	TUniqueLock NodeStatsLock(Node.StatsMutex);
	Node.Stats.Emplace(StoreStats);
	TUniqueLock CacheStatsLock(CacheStats.Mutex);
	CacheStats.StoreStats.Emplace(StoreStats);
	return StoreStats;
}

void FCache::DestroyStats(FCacheStoreIndex StoreIndex, ICacheStoreStats* Stats)
{
	checkf(Nodes.IsValidIndex(StoreIndex.Index), TEXT("Attempting to destroy stats for a cache store that is not registered to the cache."));
	FCacheStoreNode& Node = Nodes[StoreIndex.Index];
	TUniqueLock NodeStatsLock(Node.StatsMutex);
	if (Node.Stats.RemoveSingle((FCacheStoreStats*)Stats))
	{
		TUniqueLock CacheStatsLock(CacheStats.Mutex);
		CacheStats.StoreStats.RemoveAll([Stats](TUniquePtr<FCacheStoreStats>& Match)
		{
			return Match.Get() == (FCacheStoreStats*)Stats;
		});
		return;
	}
	UE_LOGFMT(LogDerivedDataCache, Fatal,
		"Failed to find {Type} cache store '{Name}' with path '{Path}' when destroying stats.",
		Stats->GetType(), Stats->GetName(), Stats->GetPath());
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Maintainer API
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FCache::AddMaintainer(ICacheStoreMaintainer* Maintainer)
{
	TUniqueLock Lock(MaintainerMutex);
	Maintainers.Add(Maintainer);
}

void FCache::RemoveMaintainer(ICacheStoreMaintainer* Maintainer)
{
	TUniqueLock Lock(MaintainerMutex);
	Maintainers.Remove(Maintainer);
}

bool FCache::IsIdle() const
{
	TSharedLock Lock(MaintainerMutex);
	return Algo::AllOf(Maintainers, &ICacheStoreMaintainer::IsIdle);
}

void FCache::BoostPriority()
{
	TSharedLock Lock(MaintainerMutex);
	for (ICacheStoreMaintainer* Maintainer : Maintainers)
	{
		Maintainer->BoostPriority();
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

ICacheEx* CreateCache()
{
	return new FCache();
}

FCachePutResponse FCachePutRequest::MakeResponse(const EStatus Status) const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	return {Name, Record.GetKey(), ApplySkipPolicy(Record, Policy), UserData, Status};
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
}

FCacheGetResponse FCacheGetRequest::MakeResponse(const EStatus Status) const
{
	return {Name, FCacheRecord(Key), UserData, Status};
}

FCachePutValueResponse FCachePutValueRequest::MakeResponse(const EStatus Status) const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	return {Name, Key, ApplySkipPolicy(Value, Policy), UserData, Status};
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
}

FCacheGetValueResponse FCacheGetValueRequest::MakeResponse(const EStatus Status) const
{
	return {Name, Key, {}, UserData, Status};
}

FCacheGetChunkResponse FCacheGetChunkRequest::MakeResponse(const EStatus Status) const
{
	return {Name, Key, Id, RawOffset, 0, {}, {}, UserData, Status};
}

} // UE::DerivedData
