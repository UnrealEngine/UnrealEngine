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

private:
	ICachePrivate& Cache;
	IRequestOwner& Owner;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** A batch forwards from the type-agnostic request flow from the cache into the type-specific request flow here. */
class FCacheBatch : public ICacheBatch
{
public:
	inline void AddRef() const
	{
		ReferenceCount.fetch_add(1, std::memory_order_relaxed);
	}

	inline void Release() const
	{
		if (ReferenceCount.fetch_sub(1, std::memory_order_acq_rel) == 1)
		{
			delete this;
		}
	}

protected:
	explicit FCacheBatch(FCacheBatchBuilder&& Builder);

protected:
	ICachePrivate& Cache;
	IRequestOwner& Owner;
	mutable std::atomic<uint32> ReferenceCount = 0;
};

FCacheBatch::FCacheBatch(FCacheBatchBuilder&& Builder)
	: Cache(Builder.GetCache())
	, Owner(Builder.GetOwner())
{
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
		CompleteWithStatus(OriginalRequests, OnComplete, EStatus::Error);
	}

protected:
	const TArray<FRequest> OriginalRequests;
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
 * Replicate visits then continue until the end of the graph or an Ok from a StopPutStore store.
 */
class FCachePutBatchBase : public FCacheBatch
{
public:
	using FCacheBatch::FCacheBatch;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** A typed batch that extracts the typed response from the resolved request. */
template <typename RequestType>
class TCachePutBatch final : public TCacheBatch<RequestType, FCachePutBatchBase>
{
public:
	using TCacheBatch<RequestType, FCachePutBatchBase>::TCacheBatch;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

template <typename RequestType>
	requires (std::is_same_v<RequestType, FCachePutRequest> || std::is_same_v<RequestType, FCachePutValueRequest>)
TCacheBatchBuilder<RequestType> BuildBatch(
	ICachePrivate& Cache,
	const TConstArrayView<RequestType> Requests,
	IRequestOwner& Owner,
	TCacheOnCompleteFor<RequestType>&& OnComplete)
{
	TCacheBatchBuilder<RequestType> Builder(Cache, Requests, Owner, MoveTemp(OnComplete));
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
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** A typed batch that extracts the typed response from the resolved request. */
template <typename RequestType>
class TCacheGetBatch final : public TCacheBatch<RequestType, FCacheGetBatchBase>
{
public:
	using TCacheBatch<RequestType, FCacheGetBatchBase>::TCacheBatch;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

template <typename RequestType>
	requires (std::is_same_v<RequestType, FCacheGetRequest> || std::is_same_v<RequestType, FCacheGetValueRequest>)
TCacheBatchBuilder<RequestType> BuildBatch(
	ICachePrivate& Cache,
	const TConstArrayView<RequestType> Requests,
	IRequestOwner& Owner,
	TCacheOnCompleteFor<RequestType>&& OnComplete)
{
	TCacheBatchBuilder<RequestType> Builder(Cache, Requests, Owner, MoveTemp(OnComplete));
	return Builder;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Chunk Batches
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

class FCacheGetChunkBatchBuilder : public TCacheBatchBuilder<FCacheGetChunkRequest>
{
public:
	using TCacheBatchBuilder<FCacheGetChunkRequest>::TCacheBatchBuilder;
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
};

FCacheGetChunkBatch::FCacheGetChunkBatch(FCacheGetChunkBatchBuilder&& Builder)
	: TCacheBatch<FCacheGetChunkRequest, FCacheGetBatchBase>(MoveTemp(Builder))
{
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static FCacheGetChunkBatchBuilder BuildBatch(
	ICachePrivate& Cache,
	const TConstArrayView<FCacheGetChunkRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheGetChunkComplete&& OnComplete)
{
	FCacheGetChunkBatchBuilder Builder(Cache, Requests, Owner, MoveTemp(OnComplete));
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
