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
	void SetFlags(ICacheStore* CacheStore, ECacheStoreFlags Flags) final;
	bool HasAllFlags(ECacheStoreFlags Flags) const final;
	void UpdateNodeFlags(uint32 OriginalEpoch);

	void AddMaintainer(ICacheStoreMaintainer* Maintainer) final;
	void RemoveMaintainer(ICacheStoreMaintainer* Maintainer) final;

	int32 AddToAsyncTaskCounter(int32 Value) final { return AsyncTaskCounter.fetch_add(Value); }

	ICacheStoreStats* CreateStats(ICacheStore* CacheStore, ECacheStoreFlags Flags, FStringView Type, FStringView Name, FStringView Path) final;
	void DestroyStats(ICacheStoreStats* Stats) final;

	void LegacyStats(FDerivedDataCacheStatsNode& OutNode) const final;
	void LegacyResourceStats(TArray<FDerivedDataCacheResourceStat>& OutStats) const final;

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
		TEXT("Attempting to add a cache store that was previously registered to the hierarchy."));
	FCacheStoreIndex Index{(uint32)Nodes.Emplace(Name, CacheStore, Flags, ECacheStoreNodeFlags::None)};
	UpdateNodeFlags(FlagsEpoch.fetch_add(1, std::memory_order_acq_rel) + 1);
	return Index;
}

void FCache::SetFlags(ICacheStore* CacheStore, ECacheStoreFlags Flags)
{
	FCacheStoreNode* Node = Algo::FindBy(Nodes, CacheStore, &FCacheStoreNode::Store);
	checkf(!!Node, TEXT("Attempting to set flags on a cache store that is not registered to the hierarchy."));
	Node->Flags.store(Flags, std::memory_order_relaxed);
	UpdateNodeFlags(FlagsEpoch.fetch_add(1, std::memory_order_acq_rel) + 1);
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

ICacheStoreStats* FCache::CreateStats(ICacheStore* CacheStore, ECacheStoreFlags Flags, FStringView Type, FStringView Name, FStringView Path)
{
	for (FCacheStoreNode& Node : Nodes)
	{
		if (Node.Store == CacheStore)
		{
			FCacheStoreStats* StoreStats = new FCacheStoreStats(CacheStats, Flags, Type, Name, Path);
			TUniqueLock NodeStatsLock(Node.StatsMutex);
			Node.Stats.Emplace(StoreStats);
			TUniqueLock CacheStatsLock(CacheStats.Mutex);
			CacheStats.StoreStats.Emplace(StoreStats);
			return StoreStats;
		}
	}
	for (;;)
	{
		UE_LOGFMT(LogDerivedDataCache, Fatal,
			"Failed to find {Type} cache store '{Name}' with path '{Path}' when creating stats.", Type, Name, Path);
	}
}

void FCache::DestroyStats(ICacheStoreStats* Stats)
{
	for (FCacheStoreNode& Node : Nodes)
	{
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
	}
	UE_LOGFMT(LogDerivedDataCache, Fatal,
		"Failed to find {Type} cache store '{Name}' with path '{Path}' when destroying stats.",
		Stats->GetType(), Stats->GetName(), Stats->GetPath());
}

void ConvertToLegacyStats(FDerivedDataCacheStatsNode& OutNode, FCacheStoreStats& Stats)
{
	EDerivedDataCacheStatus StatusCode;
	switch (Stats.StatusCode)
	{
	default:
		checkNoEntry();
		[[fallthrough]];
	case ECacheStoreStatusCode::None:
		StatusCode = EDerivedDataCacheStatus::None;
		break;
	case ECacheStoreStatusCode::Warning:
		StatusCode = EDerivedDataCacheStatus::Warning;
		break;
	case ECacheStoreStatusCode::Error:
		StatusCode = EDerivedDataCacheStatus::Error;
		break;
	}

	TUniqueLock StatsLock(Stats.Mutex);
	OutNode = FDerivedDataCacheStatsNode(Stats.Type, Stats.Path, EnumHasAnyFlags(Stats.Flags, ECacheStoreFlags::Local), StatusCode, *Stats.Status.ToString());

#if ENABLE_COOK_STATS
	FDerivedDataCacheUsageStats& UsageStats = OutNode.UsageStats.FindOrAdd({});
	UsageStats.GetStats = Stats.GetStats;
	UsageStats.PutStats = Stats.PutStats;

	for (const TTuple<FString, FString>& Attribute : Stats.Attributes)
	{
		OutNode.CustomStats.Emplace(WriteToString<64>(Stats.Name, TEXT('.'), Attribute.Key), Attribute.Value);
	}
#endif

	FMonotonicTimePoint Now = FMonotonicTimePoint::Now();
	OutNode.SpeedStats.LatencyMS = Stats.AverageLatency.GetValue(Now) * 1000.0;
	OutNode.SpeedStats.ReadSpeedMBs = Stats.AveragePhysicalReadSize.GetRate(Now) / 1024.0 / 1024.0;
	OutNode.SpeedStats.WriteSpeedMBs = Stats.AveragePhysicalWriteSize.GetRate(Now) / 1024.0 / 1024.0;

	OutNode.SetTotalPhysicalSize(Stats.TotalPhysicalSize);
}

void FCache::LegacyStats(FDerivedDataCacheStatsNode& OutNode) const
{
#if ENABLE_COOK_STATS
	FDerivedDataCacheUsageStats AggregateUsageStats;
	{
		TUniqueLock CacheStatsLock(CacheStats.Mutex);
		for (const TUniquePtr<FCacheBucketStats>& Bucket : CacheStats.BucketStats)
		{
			TUniqueLock BucketLock(Bucket->Mutex);
			AggregateUsageStats.GetStats.Combine(Bucket->GetStats);
			AggregateUsageStats.PutStats.Combine(Bucket->PutStats);
		}
	}
	OutNode.UsageStats.Add(FString(), MoveTemp(AggregateUsageStats));
#endif

	OutNode.Children.Reserve(Nodes.Num());
	for (const FCacheStoreNode& Node : Nodes)
	{
		TSharedLock NodeStatsLock(Node.StatsMutex);
		for (FCacheStoreStats* Stats : Node.Stats)
		{
			ConvertToLegacyStats(OutNode.Children.Add_GetRef(MakeShared<FDerivedDataCacheStatsNode>()).Get(), *Stats);
		}
	}
}

void FCache::LegacyResourceStats(TArray<FDerivedDataCacheResourceStat>& OutStats) const
{
#if ENABLE_COOK_STATS
	using FCallStats = FCookStats::CallStats;
	using EHitOrMiss = FCallStats::EHitOrMiss;
	using EStatType = FCallStats::EStatType;

	TArray<const FCacheBucketStats*, TInlineAllocator<64>> Buckets;
	{
		TUniqueLock CacheStatsLock(CacheStats.Mutex);
		for (const TUniquePtr<FCacheBucketStats>& Bucket : CacheStats.BucketStats)
		{
			Buckets.Add(Bucket.Get());
		}
	}

	TMap<FString, int32> BucketNameToIndex;

	for (const FCacheBucketStats* BucketStats : Buckets)
	{
		TUniqueLock BucketLock(BucketStats->Mutex);

		TStringBuilder<64> DisplayName;
		BucketStats->Bucket.ToDisplayName(DisplayName);
		FString BucketName(DisplayName);

		int32 Index;
		if (const int32* IndexPtr = BucketNameToIndex.Find(BucketName))
		{
			Index = *IndexPtr;
		}
		else
		{
			Index = OutStats.Emplace(BucketName);
			BucketNameToIndex.Add(BucketName, Index);
		}

		const int64 BuildCycles =
			BucketStats->GetStats.GetAccumulatedValueAnyThread(EHitOrMiss::Miss, EStatType::Cycles) +
			BucketStats->PutStats.GetAccumulatedValueAnyThread(EHitOrMiss::Hit, EStatType::Cycles);
		OutStats[Index] += FDerivedDataCacheResourceStat(BucketName, /*bIsGameThreadTime*/ false,
			double(BucketStats->GetStats.GetAccumulatedValueAnyThread(EHitOrMiss::Hit, EStatType::Cycles)) * FPlatformTime::GetSecondsPerCycle(),
			double(BucketStats->GetStats.GetAccumulatedValueAnyThread(EHitOrMiss::Hit, EStatType::Bytes)) / 1024.0 / 1024.0,
			BucketStats->GetStats.GetAccumulatedValueAnyThread(EHitOrMiss::Hit, EStatType::Counter),
			double(BuildCycles) * FPlatformTime::GetSecondsPerCycle(),
			double(BucketStats->PutStats.GetAccumulatedValueAnyThread(EHitOrMiss::Miss, EStatType::Bytes)) / 1024.0 / 1024.0,
			BucketStats->PutStats.GetAccumulatedValueAnyThread(EHitOrMiss::Hit, EStatType::Counter));

		const int64 MainThreadCycles =
			BucketStats->GetStats.GetAccumulatedValue(EHitOrMiss::Hit, EStatType::Cycles, /*bIsInGameThread*/ true) +
			BucketStats->GetStats.GetAccumulatedValue(EHitOrMiss::Miss, EStatType::Cycles, /*bIsInGameThread*/ true) +
			BucketStats->PutStats.GetAccumulatedValue(EHitOrMiss::Hit, EStatType::Cycles, /*bIsInGameThread*/ true) +
			BucketStats->PutStats.GetAccumulatedValue(EHitOrMiss::Miss, EStatType::Cycles, /*bIsInGameThread*/ true);
		OutStats[Index].GameThreadTimeSec += double(MainThreadCycles) * FPlatformTime::GetSecondsPerCycle();
	}

	// Add in build times from the legacy stats because those are not captured by ICacheStats.
	TArray<FDerivedDataCacheResourceStat> ResourceStats;
	GatherDerivedDataCacheResourceStats(ResourceStats);

	TMultiMap<FString, int32> LegacyNameToIndex;
	for (auto It = ResourceStats.CreateConstIterator(); It; ++It)
	{
		if (int32 ParenIndex; It->AssetType.FindChar(TEXT('('), ParenIndex))
		{
			LegacyNameToIndex.Add(It->AssetType.Left(ParenIndex - 1), It.GetIndex());
		}
		else
		{
			LegacyNameToIndex.Add(It->AssetType, It.GetIndex());
		}
	}

	for (FDerivedDataCacheResourceStat& Stat : OutStats)
	{
		double ResourceBuildTimeSec = 0.0;
		double ResourceGameThreadTimeSec = 0.0;

		TArray<int32, TInlineAllocator<4>> ResourceStatsForType;
		LegacyNameToIndex.MultiFind(Stat.AssetType, ResourceStatsForType);
		for (int32 Index : ResourceStatsForType)
		{
			const FDerivedDataCacheResourceStat& ResourceStat = ResourceStats[Index];
			ResourceBuildTimeSec += ResourceStat.BuildTimeSec;
			ResourceGameThreadTimeSec += ResourceStat.GameThreadTimeSec;
		}

		Stat.BuildTimeSec += ResourceBuildTimeSec;
		if (Stat.GameThreadTimeSec < ResourceGameThreadTimeSec)
		{
			// Add the game thread time that was tracked in excess of the cache.
			// This is an approximation of the build time.
			Stat.GameThreadTimeSec += ResourceGameThreadTimeSec - Stat.GameThreadTimeSec;
		}
	}
#endif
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
