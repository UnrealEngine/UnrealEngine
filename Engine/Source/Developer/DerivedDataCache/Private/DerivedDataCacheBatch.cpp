// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataCacheBatch.h"

#include "Containers/Array.h"
#include "DerivedDataCacheKeyFilter.h"
#include "DerivedDataCachePrivate.h"
#include "DerivedDataCacheTraits.h"
#include "DerivedDataPrivate.h"
#include "DerivedDataRequest.h"
#include "DerivedDataRequestOwner.h"
#include "Logging/StructuredLog.h"
#include "Templates/RefCounting.h"

#include <atomic>
#include <type_traits>

namespace UE::DerivedData
{

class FCacheBatchBuilder
{
public:
	explicit FCacheBatchBuilder(ICachePrivate& InCache, IRequestOwner& InOwner)
		: Cache(InCache)
		, Owner(InOwner)
	{
	}

	FCacheBatchBuilder(FCacheBatchBuilder&&) = default;
	FCacheBatchBuilder(const FCacheBatchBuilder&) = delete;

	ICachePrivate& GetCache() const { return Cache; }
	IRequestOwner& GetOwner() const { return Owner; }

	TArray<FCacheRequestIndex> TakeRequests() { return MoveTemp(Requests); }
	void ReserveRequests(const int32 Count) { Requests.Reserve(Count); }

	FCacheOwnerRequest& AddRequest(ECacheStoreRequestType Type, const FSharedString& Name, const FCacheKey& Key);
	FCacheOwnerRequest& GetRequest(int32 BatchSlot) const;
	FCacheBatchRequestState& GetBatchState(int32 BatchSlot) const;

private:
	ICachePrivate& Cache;
	IRequestOwner& Owner;
	TArray<FCacheRequestIndex> Requests;
};

FCacheOwnerRequest& FCacheBatchBuilder::AddRequest(
	const ECacheStoreRequestType Type,
	const FSharedString& Name,
	const FCacheKey& Key)
{
	FCacheRequestIndex Index;
	FCacheOwnerRequest& Request = Cache.CreateRequest(Type, Name, Key, Index);
	Cache.GetBatchState(Index).BatchSlot = Requests.Num();
	Requests.Add(Index);
	return Request;
}

FCacheOwnerRequest& FCacheBatchBuilder::GetRequest(const int32 BatchSlot) const
{
	return Cache.GetRequest(Requests[BatchSlot]);
}

FCacheBatchRequestState& FCacheBatchBuilder::GetBatchState(const int32 BatchSlot) const
{
	return Cache.GetBatchState(Requests[BatchSlot]);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** A batch forwards from the type-agnostic request flow from the cache into the type-specific request flow here. */
class FCacheBatch : public ICacheBatch
{
public:
	void Start();

	inline void AddRef() const final
	{
		ReferenceCount.fetch_add(1, std::memory_order_relaxed);
	}

	inline void Release() const final
	{
		if (ReferenceCount.fetch_sub(1, std::memory_order_acq_rel) == 1)
		{
			delete this;
		}
	}

	// ICacheBatch Interface

	void SendResponse(FCacheRequestIndex Index, EStatus Status) final;

protected:
	explicit FCacheBatch(FCacheBatchBuilder&& Builder);
	~FCacheBatch() override;

	/** Builds the response for the request and invokes the completion callback. */
	virtual void DeliverResponse(FCacheRequestIndex Index, EStatus Status) = 0;

protected:
	ICachePrivate& Cache;
	IRequestOwner& Owner;
	const TArray<FCacheRequestIndex> Requests;
	mutable std::atomic<uint32> ReferenceCount = 0;
};

FCacheBatch::FCacheBatch(FCacheBatchBuilder&& Builder)
	: Cache(Builder.GetCache())
	, Owner(Builder.GetOwner())
	, Requests(Builder.TakeRequests())
{
	for (const FCacheRequestIndex Index : Requests)
	{
		Cache.SetRequestBatch(Index, *this);
	}
}

FCacheBatch::~FCacheBatch()
{
	for (const FCacheRequestIndex Index : Requests)
	{
		Cache.FreeRequest(Index);
	}
}

void FCacheBatch::Start()
{
	for (const FCacheRequestIndex Index : Requests)
	{
		StartRequest(Index);
	}
}

void FCacheBatch::SendResponse(const FCacheRequestIndex Index, const EStatus Status)
{
	FRequestBarrier Barrier(Owner, ERequestBarrierFlags::Priority);
	return DeliverResponse(Index, Status);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

template <typename RequestType>
class TCacheBatchBuilder : public FCacheBatchBuilder
{
public:
	explicit TCacheBatchBuilder(
		ICachePrivate& InCache,
		const TConstArrayView<RequestType> InRequests,
		IRequestOwner& InOwner,
		TCacheOnCompleteFor<RequestType>&& InOnComplete)
		: FCacheBatchBuilder(InCache, InOwner)
		, OriginalRequests(InRequests)
		, OnComplete(MoveTemp(InOnComplete))
	{
	}

	TArray<RequestType> TakeOriginalRequests() { return MoveTemp(OriginalRequests); }
	TCacheOnCompleteFor<RequestType> TakeOnComplete() { return MoveTemp(OnComplete); }

private:
	TArray<RequestType> OriginalRequests;
	TCacheOnCompleteFor<RequestType> OnComplete;
};

/** A typed batch manages the typed state passed from and to the caller. */
template <typename RequestType, typename BaseType>
class TCacheBatch : public BaseType
{
public:
	using FRequest = RequestType;
	using FResponse = TCacheResponseFor<RequestType>;
	using FOnComplete = TCacheOnCompleteFor<RequestType>;

	explicit TCacheBatch(TCacheBatchBuilder<RequestType>&& Builder)
		: BaseType((FCacheBatchBuilder&&)Builder)
		, OriginalRequests(Builder.TakeOriginalRequests())
		, OnComplete(Builder.TakeOnComplete())
	{
	}

protected:
	void CompleteResponse(const int32 Slot, FResponse&& Response)
	{
		OnComplete(MoveTemp(Response));
	}

protected:
	const TArray<FRequest> OriginalRequests;
private:
	FOnComplete OnComplete;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Put Batches
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Flow for a batch of store-class requests.
 *
 * A put visits every store that its policy and the store flags allow.
 * A put is resolved by the first Store visit that returns Ok from a queryable store.
 * Replicate visits then continue until the end of the graph or an Ok from a StopPutStore store.
 */
class FCachePutBatchBase : public FCacheBatch
{
public:
	using FCacheBatch::FCacheBatch;

	void StartRequest(FCacheRequestIndex Index) final;

private:
	/** Fails the request if its value data does not match the raw hash and raw size of the value. */
	bool TryFailInvalidData(FCacheRequestIndex Index);

	/** Dispatches the request to the next store. Finishes the request at the end of the graph. */
	void DispatchRequest(FCacheRequestIndex Index);
};

void FCachePutBatchBase::StartRequest(const FCacheRequestIndex Index)
{
	if (TryFailInvalidData(Index))
	{
		return;
	}
	DispatchRequest(Index);
}

bool FCachePutBatchBase::TryFailInvalidData(const FCacheRequestIndex Index)
{
	const FCacheOwnerRequest& Request = Cache.GetRequest(Index);
	bool bInvalidData = false;
	for (const FValueWithId& Value : Request.ReadValues())
	{
		if (Value.HasData() &&
			(Value.GetData().GetRawHash() != Value.GetRawHash() || Value.GetData().GetRawSize() != Value.GetRawSize()))
		{
			if (Request.GetType() == ECacheStoreRequestType::Record)
			{
				UE_LOGFMT(LogDerivedDataCache, Error,
					"Put of {Key} from '{Name}' contains value {Id} with data with raw hash {DataRawHash} and "
					"raw size {DataRawSize} that does not match its raw hash {RawHash} and raw size {RawSize}.",
					Request.GetKey(), Request.GetName(), Value.GetId(), Value.GetData().GetRawHash(),
					Value.GetData().GetRawSize(), Value.GetRawHash(), Value.GetRawSize());
			}
			else
			{
				UE_LOGFMT(LogDerivedDataCache, Error,
					"Put of {Key} from '{Name}' contains a value with data with raw hash {DataRawHash} and "
					"raw size {DataRawSize} that does not match its raw hash {RawHash} and raw size {RawSize}.",
					Request.GetKey(), Request.GetName(), Value.GetData().GetRawHash(),
					Value.GetData().GetRawSize(), Value.GetRawHash(), Value.GetRawSize());
			}
			bInvalidData = true;
		}
	}

	if (bInvalidData)
	{
		Cache.FinishAndReleaseRequest(Index, EStatus::Error);
	}
	return bInvalidData;
}

void FCachePutBatchBase::DispatchRequest(const FCacheRequestIndex Index)
{
	Cache.FinishAndReleaseRequest(Index, EStatus::Error);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** A typed batch that extracts the typed response from the resolved request. */
template <typename RequestType>
class TCachePutBatch final : public TCacheBatch<RequestType, FCachePutBatchBase>
{
public:
	using TCacheBatch<RequestType, FCachePutBatchBase>::TCacheBatch;

private:
	void DeliverResponse(FCacheRequestIndex Index, EStatus Status) final;
};

template <typename RequestType>
void TCachePutBatch<RequestType>::DeliverResponse(const FCacheRequestIndex Index, const EStatus Status)
{
	const FCacheOwnerRequest& Request = this->Cache.GetRequest(Index);
	const int32 Slot = this->Cache.GetBatchState(Index).BatchSlot;
	const RequestType& OriginalRequest = this->OriginalRequests[Slot];
	this->CompleteResponse(Slot, OriginalRequest.MakeResponse(Status));
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

template <typename RequestType>
	requires (std::is_same_v<RequestType, FCachePutRequest> || std::is_same_v<RequestType, FCachePutValueRequest>)
TCacheBatchBuilder<RequestType> BuildBatch(
	ICachePrivate& Cache,
	const TConstArrayView<RequestType> Requests,
	IRequestOwner& Owner,
	TCacheOnCompleteFor<RequestType>&& OnComplete)
{
	constexpr bool bIsRecord = std::is_same_v<RequestType, FCachePutRequest>;
	constexpr ECacheStoreRequestType RequestDataType =
		bIsRecord ? ECacheStoreRequestType::Record : ECacheStoreRequestType::Value;

	TCacheBatchBuilder<RequestType> Builder(Cache, Requests, Owner, MoveTemp(OnComplete));
	Builder.ReserveRequests(Requests.Num());
	for (const RequestType& OriginalRequest : Requests)
	{
		FCacheOwnerRequest& Request = Builder.AddRequest(RequestDataType, OriginalRequest.Name, GetCacheKey(OriginalRequest));
	}
	return Builder;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Get Batches
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Flow for a batch of query-class requests.
 *
 * A get visits every store that its policy and the query flags allow until an Ok visit, which resolves the request.
 * Replicate visits are then performed for earlier stores and later local stores that the policy allows.
 * Later stores that did not receive Replicate visits then receive Touch visits.
 */
class FCacheGetBatchBase : public FCacheBatch
{
public:
	using FCacheBatch::FCacheBatch;

	void StartRequest(FCacheRequestIndex Index) final { DispatchRequest(Index); }

private:
	/** Dispatches the request to the next store that can query. Finishes the request at the end of the graph. */
	void DispatchRequest(FCacheRequestIndex Index);
};

void FCacheGetBatchBase::DispatchRequest(const FCacheRequestIndex Index)
{
	Cache.FinishAndReleaseRequest(Index, EStatus::Error);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** A typed batch that extracts the typed response from the resolved request. */
template <typename RequestType>
class TCacheGetBatch final : public TCacheBatch<RequestType, FCacheGetBatchBase>
{
public:
	using TCacheBatch<RequestType, FCacheGetBatchBase>::TCacheBatch;

private:
	void DeliverResponse(FCacheRequestIndex Index, EStatus Status) final;
};

template <typename RequestType>
void TCacheGetBatch<RequestType>::DeliverResponse(const FCacheRequestIndex Index, const EStatus Status)
{
	const FCacheOwnerRequest& Request = this->Cache.GetRequest(Index);
	const int32 Slot = this->Cache.GetBatchState(Index).BatchSlot;
	const RequestType& OriginalRequest = this->OriginalRequests[Slot];
	this->CompleteResponse(Slot, OriginalRequest.MakeResponse(Status));
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

template <typename RequestType>
	requires (std::is_same_v<RequestType, FCacheGetRequest> || std::is_same_v<RequestType, FCacheGetValueRequest>)
TCacheBatchBuilder<RequestType> BuildBatch(
	ICachePrivate& Cache,
	const TConstArrayView<RequestType> Requests,
	IRequestOwner& Owner,
	TCacheOnCompleteFor<RequestType>&& OnComplete)
{
	constexpr bool bIsRecord = std::is_same_v<RequestType, FCacheGetRequest>;
	constexpr ECacheStoreRequestType RequestDataType =
		bIsRecord ? ECacheStoreRequestType::Record : ECacheStoreRequestType::Value;

	TCacheBatchBuilder<RequestType> Builder(Cache, Requests, Owner, MoveTemp(OnComplete));
	Builder.ReserveRequests(Requests.Num());
	for (const RequestType& OriginalRequest : Requests)
	{
		FCacheOwnerRequest& Request = Builder.AddRequest(RequestDataType, OriginalRequest.Name, OriginalRequest.Key);
	}
	return Builder;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Chunk Batches
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** Returns the ID of the value on the request that the chunk request will be served from. */
[[nodiscard]] static const FValueId& GetChunkRequestValueId(const FCacheGetChunkRequest& Request)
{
	return Request.Id.IsValid() ? Request.Id : GetCacheValueId();
}

/** Maps a chunk request from its original request to the value or chunk it will be served from. */
struct FCacheChunkSlot
{
	/** Index of the chunk request within OriginalRequests. */
	int32 RequestSlot = INDEX_NONE;
	/** Index of its chunk on the request, or INDEX_NONE when it is served from the value. */
	int32 ChunkIndex = INDEX_NONE;
};

/** Mappings of chunk requests within a request, indexed by the batch slot of the request. */
using FCacheChunkRequestSlot = TArray<FCacheChunkSlot, TInlineAllocator<8>>;

class FCacheGetChunkBatchBuilder : public TCacheBatchBuilder<FCacheGetChunkRequest>
{
public:
	using TCacheBatchBuilder<FCacheGetChunkRequest>::TCacheBatchBuilder;

	TArray<FCacheChunkRequestSlot, TInlineAllocator<1>> RequestSlots;
};

/**
 * Flow for a batch of chunk requests.
 *
 * Chunk requests that share a key become one record or value request.
 * This lets them traverse, recover, replicate, and touch through the standard get flow.
 * Only a chunk request that reads a sub-range of a value adds a chunk to that request to hold the data.
 * A request that skips the data, or that reads the whole value, is served from the value itself.
 *
 * Chunks cannot be stored back to other stores from sub-ranges.
 * A sub-range request expands to a whole-value read on a visit that will replicate to earlier stores if Ok.
 */
class FCacheGetChunkBatch final : public TCacheBatch<FCacheGetChunkRequest, FCacheGetBatchBase>
{
public:
	explicit FCacheGetChunkBatch(FCacheGetChunkBatchBuilder&& Builder);

private:
	void DeliverResponse(FCacheRequestIndex Index, EStatus Status) final;

private:
	const TArray<FCacheChunkRequestSlot, TInlineAllocator<1>> RequestSlots;
};

FCacheGetChunkBatch::FCacheGetChunkBatch(FCacheGetChunkBatchBuilder&& Builder)
	: TCacheBatch<FCacheGetChunkRequest, FCacheGetBatchBase>(MoveTemp(Builder))
	, RequestSlots(MoveTemp(Builder.RequestSlots))
{
}

void FCacheGetChunkBatch::DeliverResponse(const FCacheRequestIndex Index, const EStatus Status)
{
	const FCacheBatchRequestState& Request = Cache.GetBatchState(Index);
	uint64 LogicalSize = 0;
	for (const FCacheChunkSlot& ChunkSlot : RequestSlots[Cache.GetBatchState(Index).BatchSlot])
	{
		const int32 Slot = ChunkSlot.RequestSlot;
		const FCacheGetChunkRequest& OriginalRequest = OriginalRequests[Slot];
		CompleteResponse(Slot, OriginalRequest.MakeResponse(Status));
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static FCacheGetChunkBatchBuilder BuildBatch(
	ICachePrivate& Cache,
	const TConstArrayView<FCacheGetChunkRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheGetChunkComplete&& OnComplete)
{
	FCacheGetChunkBatchBuilder Builder(Cache, Requests, Owner, MoveTemp(OnComplete));
	// Group chunk requests that share their key, request type, and cache policy.
	// Grouping allows the cache stores to process related chunks together to minimize re-querying.
	TMap<TTuple<FCacheKey, ECacheStoreRequestType, ECachePolicy>, int32> BatchSlotByKey;
	const int32 RequestCount = Requests.Num();
	for (int32 Slot = 0; Slot < RequestCount; ++Slot)
	{
		const FCacheGetChunkRequest& OriginalRequest = Requests[Slot];

		const ECacheStoreRequestType RequestDataType =
			OriginalRequest.Id.IsValid() ? ECacheStoreRequestType::Record : ECacheStoreRequestType::Value;

		const bool bSkipData = EnumHasAnyFlags(OriginalRequest.Policy, ECachePolicy::SkipData);
		const TTuple<FCacheKey, ECacheStoreRequestType, ECachePolicy> GroupKey =
			MakeTuple(OriginalRequest.Key, RequestDataType,
				OriginalRequest.Policy & (ECachePolicy::Local | ECachePolicy::Remote | ECachePolicy::SkipData));

		FCacheOwnerRequest* Request = nullptr;

		int32 BatchSlot;
		if (const int32* ExistingBatchSlot = BatchSlotByKey.Find(GroupKey))
		{
			BatchSlot = *ExistingBatchSlot;
			Request = &Builder.GetRequest(BatchSlot);
		}
		else
		{
			BatchSlot = Builder.RequestSlots.AddDefaulted();
			Request = &Builder.AddRequest(RequestDataType, OriginalRequest.Name, OriginalRequest.Key);
			BatchSlotByKey.Add(GroupKey, BatchSlot);
		}

		int32 ChunkIndex = INDEX_NONE;
		if (!bSkipData && (OriginalRequest.RawOffset != 0 || OriginalRequest.RawSize != MAX_uint64))
		{
			ChunkIndex = Request->AddChunk(GetChunkRequestValueId(OriginalRequest), OriginalRequest.RawOffset, OriginalRequest.RawSize, OriginalRequest.RawHash);
		}
		Builder.RequestSlots[BatchSlot].Add({Slot, ChunkIndex});
	}
	return Builder;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Batch Creation
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

template <typename BatchType, typename RequestType>
static void StartBatch(
	ICachePrivate& Cache,
	const TConstArrayView<RequestType> Requests,
	IRequestOwner& Owner,
	TCacheOnCompleteFor<RequestType>&& OnComplete)
{
	if (Requests.IsEmpty())
	{
		return;
	}

	if (!OnComplete)
	{
		OnComplete = [](TCacheResponseFor<RequestType>&&) {};
	}

	if (Owner.IsCanceled())
	{
		return CompleteWithStatus(Requests, OnComplete, EStatus::Canceled);
	}

	TRefCountPtr<FCacheBatch> Batch = new BatchType(BuildBatch(Cache, Requests, Owner, MoveTemp(OnComplete)));
	Batch->Start();
}

void BeginBatch(ICachePrivate& Cache, const TConstArrayView<FCachePutRequest> Requests, IRequestOwner& Owner, FOnCachePutComplete&& OnComplete)
{
	StartBatch<TCachePutBatch<FCachePutRequest>>(Cache, Requests, Owner, MoveTemp(OnComplete));
}

void BeginBatch(ICachePrivate& Cache, const TConstArrayView<FCacheGetRequest> Requests, IRequestOwner& Owner, FOnCacheGetComplete&& OnComplete)
{
	StartBatch<TCacheGetBatch<FCacheGetRequest>>(Cache, Requests, Owner, MoveTemp(OnComplete));
}

void BeginBatch(ICachePrivate& Cache, const TConstArrayView<FCachePutValueRequest> Requests, IRequestOwner& Owner, FOnCachePutValueComplete&& OnComplete)
{
	StartBatch<TCachePutBatch<FCachePutValueRequest>>(Cache, Requests, Owner, MoveTemp(OnComplete));
}

void BeginBatch(ICachePrivate& Cache, const TConstArrayView<FCacheGetValueRequest> Requests, IRequestOwner& Owner, FOnCacheGetValueComplete&& OnComplete)
{
	StartBatch<TCacheGetBatch<FCacheGetValueRequest>>(Cache, Requests, Owner, MoveTemp(OnComplete));
}

void BeginBatch(ICachePrivate& Cache, const TConstArrayView<FCacheGetChunkRequest> Requests, IRequestOwner& Owner, FOnCacheGetChunkComplete&& OnComplete)
{
	StartBatch<FCacheGetChunkBatch>(Cache, Requests, Owner, MoveTemp(OnComplete));
}

} // UE::DerivedData
