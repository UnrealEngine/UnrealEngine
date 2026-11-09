// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataCache.h"
#include "DerivedDataCachePrivate.h"

#include "Algo/AllOf.h"
#include "Algo/Find.h"
#include "Async/SharedLock.h"
#include "Async/SharedMutex.h"
#include "Async/UniqueLock.h"
#include "Containers/ConcurrentChunkedSparseArray.h"
#include "Containers/SharedString.h"
#include "DerivedDataCacheBatch.h"
#include "DerivedDataCacheKeyFilter.h"
#include "DerivedDataCacheMaintainer.h"
#include "DerivedDataCacheMethod.h"
#include "DerivedDataCacheReplay.h"
#include "DerivedDataCacheStats.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataCacheVerify.h"
#include "DerivedDataPrivate.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Logging/StructuredLog.h"
#include "Templates/Projection.h"

#include <atomic>

namespace UE::DerivedData
{

class FCache final : public ICacheEx, public ICachePrivate, public ICacheStoreOwner, public ICacheStoreMaintainer
{
	struct FRequestState
	{
		inline FRequestState(
			uint64 InSeqNo,
			ECacheStoreRequestType Type,
			const FSharedString& Name,
			const FCacheKey& Key)
			: SeqNo(InSeqNo)
			, Request(Type, Name, Key)
		{
		}

		/** Sequence number to uniquely identify this request and to order it relative to other requests. */
		const uint64 SeqNo;
		/** Request state shared between the cache, the cache stores, and the batch. */
		FCacheOwnerRequest Request;
		/** Batch state for the request. Consider this private to the batch. */
		FCacheBatchRequestState BatchState;
		/** Batch that owns this request. Reset when the request is released, which makes null mean released. */
		TRefCountPtr<ICacheBatch> Batch;
		/** Whether the completion callback for this request has been invoked. */
		std::atomic<bool> bResolved = false;
	};

public:
	FCache() = default;
	~FCache() final;

	FCache(const FCache&) = delete;
	FCache& operator=(const FCache&) = delete;

	ICacheStoreOwner& GetCacheStoreOwner() final { return *this; }
	ICacheStoreMaintainer& GetMaintainer() final { return *this; }

	// Cache API

	void Put(TConstArrayView<FCachePutRequest> Requests, IRequestOwner& Owner, FOnCachePutComplete&& OnComplete) final;
	void Get(TConstArrayView<FCacheGetRequest> Requests, IRequestOwner& Owner, FOnCacheGetComplete&& OnComplete) final;
	void PutValue(TConstArrayView<FCachePutValueRequest> Requests, IRequestOwner& Owner, FOnCachePutValueComplete&& OnComplete) final;
	void GetValue(TConstArrayView<FCacheGetValueRequest> Requests, IRequestOwner& Owner, FOnCacheGetValueComplete&& OnComplete) final;
	void GetChunks(TConstArrayView<FCacheGetChunkRequest> Requests, IRequestOwner& Owner, FOnCacheGetChunkComplete&& OnComplete) final;

	// Request API

	FCacheOwnerRequest& GetRequest(const FCacheRequestIndex Index) final { return RequestTable[Index.Index].Request; }
	FCacheBatchRequestState& GetBatchState(const FCacheRequestIndex Index) final { return RequestTable[Index.Index].BatchState; }

	FCacheOwnerRequest& CreateRequest(
		ECacheStoreRequestType Type,
		const FSharedString& Name,
		const FCacheKey& Key,
		FCacheRequestIndex& OutIndex) final;

	void SetRequestBatch(FCacheRequestIndex Index, ICacheBatch& Batch) final;

	void FinishRequest(FCacheRequestIndex Index, EStatus Status) final;
	void ReleaseRequest(FCacheRequestIndex Index) final;
	void FinishAndReleaseRequest(FCacheRequestIndex Index, EStatus Status) final;
	void FreeRequest(FCacheRequestIndex Index) final;

	// Graph API

	FCacheStoreIndex Add(const FSharedString& Name, ICacheStore* CacheStore, ECacheStoreFlags Flags) final;
	void SetFlags(FCacheStoreIndex StoreIndex, ECacheStoreFlags Flags) final;
	FCacheStoreFlagMasks GetFlags() const final;
	void UpdateStoreFlags();

	// Shut Down / Wait API

	bool IsShuttingDown() const final { return bShuttingDown.load(std::memory_order_relaxed); }
	void SetShuttingDown() final { bShuttingDown.store(true, std::memory_order_relaxed); }
	void WaitForIdle() final;

	int32 AddToAsyncTaskCounter(int32 Value) final { return AsyncTaskCounter.fetch_add(Value); }

	// Replay API

	void StartReplay(
		TNotNull<TUniquePtr<ICacheReplayWriter>> Writer,
		const FCacheKeyFilter& KeyFilter,
		const FCacheMethodFilter& MethodFilter) final;
	TNotNull<TUniquePtr<ICacheReplayWriter>> StopReplay() final;

	FCacheReplayEpoch GetReplayEpoch() const final { return ReplayEpoch.load(std::memory_order_acquire); }

	void VisitReplayWriter(
		FCacheReplayEpoch CapturedReplayEpoch,
		TFunctionWithContext<void (ICacheReplayWriter&, const FCacheKeyFilter&, const FCacheMethodFilter&)> Visitor) final;

	// Verify API

	void Verify(const FCacheKeyFilter& Filter, ECacheVerifyPolicy Policy, FStringView DumpDirectory) final;
	void GatherVerifyStats(FDerivedDataCacheVerificationStats& OutStats) const final;

	FCacheVerifier& GetVerifier() final { return Verifier; }

	// Stats API

	ICacheStoreStats& GetStoreStats(FCacheStoreIndex StoreIndex) final;
	const FCacheStats& GetCacheStats() const final { return CacheStats; }

	// Maintainer API

	bool IsIdle() const final;
	void BoostPriority() final;

	void AddMaintainer(ICacheStoreMaintainer* Maintainer) final;
	void RemoveMaintainer(ICacheStoreMaintainer* Maintainer) final;

private:
	// Private API

	FRequestState& GetRequestState(const FCacheRequestIndex Index) { return RequestTable[Index.Index]; }
	const FRequestState& GetRequestState(const FCacheRequestIndex Index) const { return RequestTable[Index.Index]; }

private:
	// Request

	TConcurrentChunkedSparseArray<FRequestState, 1024> RequestTable;
	std::atomic<uint64> NextSeqNo = 0;

	// Graph

	struct FCacheStoreNode
	{
		FSharedString Name;
		TUniquePtr<ICacheStore> Store;
		std::atomic<ECacheStoreFlags> Flags = ECacheStoreFlags::None;
		FCacheStoreStats* Stats = nullptr;
	};

	/** Populated by Add before the first request is created and then constant. */
	TArray<FCacheStoreNode, TFixedAllocator<FCacheStoreMask::MaxStores>> Nodes;
	FCacheStoreFlagMasks FlagMasks;
	mutable FSharedMutex FlagMasksMutex;

	// Shut Down / Wait

	std::atomic<int32> AsyncTaskCounter = 0;
	std::atomic<bool> bShuttingDown = false;

	// Replay

	TUniquePtr<ICacheReplayWriter> ReplayWriter;
	FCacheKeyFilter ReplayKeyFilter;
	FCacheMethodFilter ReplayMethodFilter;
	std::atomic<FCacheReplayEpoch> ReplayEpoch; // Write under ReplayMutex
	mutable FSharedMutex ReplayMutex;

	// Verify

	FCacheVerifier Verifier;

	// Stats

	FCacheStats CacheStats;

	// Maintainer

	TArray<ICacheStoreMaintainer*> Maintainers;
	mutable FSharedMutex MaintainerMutex;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCache::~FCache()
{
	SetShuttingDown();
	WaitForIdle();

	// Delete stores first because they call back into members such as RemoveMaintainer when they are destroyed.
	Nodes.Empty();
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Cache API
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FCache::Put(TConstArrayView<FCachePutRequest> Requests, IRequestOwner& Owner, FOnCachePutComplete&& OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DDC_Put);
	BeginBatch(*this, Requests, Owner, MoveTemp(OnComplete));
}

void FCache::Get(TConstArrayView<FCacheGetRequest> Requests, IRequestOwner& Owner, FOnCacheGetComplete&& OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DDC_Get);
	BeginBatch(*this, Requests, Owner, MoveTemp(OnComplete));
}

void FCache::PutValue(TConstArrayView<FCachePutValueRequest> Requests, IRequestOwner& Owner, FOnCachePutValueComplete&& OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DDC_PutValue);
	BeginBatch(*this, Requests, Owner, MoveTemp(OnComplete));
}

void FCache::GetValue(TConstArrayView<FCacheGetValueRequest> Requests, IRequestOwner& Owner, FOnCacheGetValueComplete&& OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DDC_GetValue);
	BeginBatch(*this, Requests, Owner, MoveTemp(OnComplete));
}

void FCache::GetChunks(TConstArrayView<FCacheGetChunkRequest> Requests, IRequestOwner& Owner, FOnCacheGetChunkComplete&& OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DDC_GetChunks);
	BeginBatch(*this, Requests, Owner, MoveTemp(OnComplete));
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Request API
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCacheOwnerRequest& FCache::CreateRequest(
	const ECacheStoreRequestType Type,
	const FSharedString& Name,
	const FCacheKey& Key,
	FCacheRequestIndex& OutIndex)
{
	const uint64 SeqNo = NextSeqNo.fetch_add(1, std::memory_order_relaxed);
	UE_CLOGFMT(SeqNo >= (uint64(1) << 56), LogDerivedDataCache, Fatal, "Exceeded maximum sequence number.");

	const uint32 Index = RequestTable.Emplace(SeqNo, Type, Name, Key);
	OutIndex = FCacheRequestIndex{Index};
	return RequestTable[Index].Request;
}

void FCache::SetRequestBatch(const FCacheRequestIndex Index, ICacheBatch& Batch)
{
	FRequestState& State = GetRequestState(Index);
	State.Batch = &Batch;
}

void FCache::FinishRequest(const FCacheRequestIndex Index, const EStatus Status)
{
	FRequestState& State = GetRequestState(Index);
	if (State.bResolved.exchange(true, std::memory_order_acq_rel))
	{
		return;
	}

	const TRefCountPtr<ICacheBatch> Batch = State.Batch;
	Batch->SendResponse(Index, Status);
}

void FCache::ReleaseRequest(const FCacheRequestIndex Index)
{
	FRequestState& State = GetRequestState(Index);
	UE_CLOGFMT(!State.bResolved.load(std::memory_order_relaxed), LogDerivedDataCache, Fatal,
		"Attempting to release request {SeqNo:L} for {Key} from '{Name}' before it has resolved.",
		State.SeqNo, State.Request.GetKey(), State.Request.GetName());
	UE_CLOGFMT(!State.Batch, LogDerivedDataCache, Fatal,
		"Attempting to release request {SeqNo:L} for {Key} from '{Name}' after it has been released.",
		State.SeqNo, State.Request.GetKey(), State.Request.GetName());
	State.Request.SetOp(ECacheStoreOp::Complete);
	State.Batch.SafeRelease();
}

void FCache::FinishAndReleaseRequest(const FCacheRequestIndex Index, const EStatus Status)
{
	FinishRequest(Index, Status);
	ReleaseRequest(Index);
}

void FCache::FreeRequest(const FCacheRequestIndex Index)
{
	RequestTable.RemoveAt(Index.Index);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Graph API
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCacheStoreIndex FCache::Add(const FSharedString& Name, ICacheStore* CacheStore, ECacheStoreFlags Flags)
{
	UE_CLOGFMT(NextSeqNo.load(std::memory_order_relaxed) > 0, LogDerivedDataCache, Fatal,
		"Attempting to add cache store '{Name}' after the cache has created a request.", Name);
	UE_CLOGFMT(Algo::FindBy(Nodes, CacheStore, Projection(&FCacheStoreNode::Store, &TUniquePtr<ICacheStore>::Get)),
		LogDerivedDataCache, Fatal,
		"Attempting to add cache store '{Name}' that was previously registered to the cache.", Name);
	UE_CLOGFMT(uint32(Nodes.Num()) == FCacheStoreMask::MaxStores, LogDerivedDataCache, Fatal,
		"The cache graph is limited to {MaxStores} cache stores by the size of its store masks. "
		"Failed to add cache store '{Name}'.", FCacheStoreMask::MaxStores, Name);
	FCacheStoreStats* Stats = new FCacheStoreStats(CacheStats, Flags, Name);
	{
		TUniqueLock CacheStatsLock(CacheStats.Mutex);
		CacheStats.StoreStats.Emplace(Stats);
	}
	TUniqueLock Lock(FlagMasksMutex);
	const FCacheStoreIndex Index{uint32(Nodes.Emplace(Name, TUniquePtr<ICacheStore>(CacheStore), Flags, Stats))};
	UpdateStoreFlags();
	return Index;
}

void FCache::SetFlags(FCacheStoreIndex StoreIndex, ECacheStoreFlags Flags)
{
	checkf(Nodes.IsValidIndex(StoreIndex.Index), TEXT("Attempting to set flags on a cache store that is not registered to the cache."));
	FCacheStoreNode& Node = Nodes[StoreIndex.Index];
	Node.Stats->SetFlags(Flags);
	TUniqueLock Lock(FlagMasksMutex);
	Node.Flags.store(Flags, std::memory_order_relaxed);
	UpdateStoreFlags();
}

FCacheStoreFlagMasks FCache::GetFlags() const
{
	TSharedLock Lock(FlagMasksMutex);
	return FlagMasks;
}

void FCache::UpdateStoreFlags()
{
	FlagMasks = {};
	for (const FCacheStoreIndex StoreIndex : FCacheStoreMask::EarlierThan({uint32(Nodes.Num())}))
	{
		FlagMasks.Add(StoreIndex, Nodes[StoreIndex.Index].Flags.load(std::memory_order_relaxed));
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Shut Down / Wait API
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
			UE_LOGFMT(LogDerivedDataCache, Log, "Waited {WaitTime}s for Derived Data Cache to finish {TaskCount} tasks...",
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
	ReplayEpoch.store(ReplayEpoch.load(std::memory_order_relaxed).Next(), std::memory_order_release);
}

TNotNull<TUniquePtr<ICacheReplayWriter>> FCache::StopReplay()
{
	TUniqueLock Lock(ReplayMutex);
	checkf(ReplayWriter, TEXT("StopReplay called while no replay writer is active."));
	ReplayEpoch.store(ReplayEpoch.load(std::memory_order_relaxed).Next(), std::memory_order_release);
	ReplayKeyFilter = {};
	ReplayMethodFilter = {};
	return MoveTemp(ReplayWriter);
}

void FCache::VisitReplayWriter(
	const FCacheReplayEpoch CapturedReplayEpoch,
	const TFunctionWithContext<void (ICacheReplayWriter&, const FCacheKeyFilter&, const FCacheMethodFilter&)> Visitor)
{
	if (!CapturedReplayEpoch.IsActive())
	{
		return;
	}

	TSharedLock Lock(ReplayMutex);
	if (ReplayEpoch.load(std::memory_order_acquire) == CapturedReplayEpoch && ReplayWriter)
	{
		Visitor(*ReplayWriter, ReplayKeyFilter, ReplayMethodFilter);
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Verify API
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FCache::Verify(const FCacheKeyFilter& Filter, ECacheVerifyPolicy Policy, FStringView DumpDirectory)
{
	Verifier.Configure(Filter, Policy, DumpDirectory);
}

void FCache::GatherVerifyStats(FDerivedDataCacheVerificationStats& OutStats) const
{
	Verifier.GatherStats(OutStats);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Stats API
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

ICacheStoreStats& FCache::GetStoreStats(FCacheStoreIndex StoreIndex)
{
	checkf(Nodes.IsValidIndex(StoreIndex.Index), TEXT("Attempting to get stats for a cache store that is not registered to the cache."));
	return *Nodes[StoreIndex.Index].Stats;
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
	return {Name, ApplySkipPolicy(Record, Policy), UserData, Status};
}

FCacheGetResponse FCacheGetRequest::MakeResponse(const EStatus Status) const
{
	return {Name, FCacheRecord(Key), UserData, Status};
}

FCachePutValueResponse FCachePutValueRequest::MakeResponse(const EStatus Status) const
{
	return {Name, Key, ApplySkipPolicy(Value, Policy), UserData, Status};
}

FCacheGetValueResponse FCacheGetValueRequest::MakeResponse(const EStatus Status) const
{
	return {Name, Key, {}, UserData, Status};
}

FCacheGetChunkResponse FCacheGetChunkRequest::MakeResponse(const EStatus Status) const
{
	return {Name, Key, Id, RawOffset, 0, {}, {}, UserData, Status};
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCacheOwnerRequest::FCacheOwnerRequest(ECacheStoreRequestType InType, const FSharedString& InName, const FCacheKey& InKey)
{
	Type = InType;
	Name = InName;
	Key = InKey;
}

int32 FCacheOwnerRequest::AddChunk(const FValueId& Id, const uint64 RawOffset, const uint64 RawSize, const FIoHash& RawHash)
{
	FCacheChunk& Chunk = Chunks.AddDefaulted_GetRef();
	Chunk.Id = Id;
	Chunk.RawOffset = RawOffset;
	Chunk.RawSize = RawSize;
	Chunk.RawHash = RawHash;
	return Chunks.Num() - 1;
}

} // UE::DerivedData
