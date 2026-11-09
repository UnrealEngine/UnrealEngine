// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DerivedDataCacheStore.h"
#include "HAL/Platform.h"
#include "Misc/UEOps.h"
#include "Templates/FunctionWithContext.h"

namespace UE::DerivedData { class FCacheKeyFilter; }
namespace UE::DerivedData { class FCacheMethodFilter; }
namespace UE::DerivedData { class FCacheOwnerRequest; }
namespace UE::DerivedData { class FCacheVerifier; }
namespace UE::DerivedData { class ICacheBatch; }
namespace UE::DerivedData { class ICacheReplayWriter; }
namespace UE::DerivedData { struct FCacheBatchRequestState; }
namespace UE::DerivedData { struct FCacheReplayEpoch; }

namespace UE::DerivedData
{

UE_OPS_NAMESPACE_VISIBLE()

class ICachePrivate
{
public:
	// Request API

	/** Returns the request at the index in the request table. */
	virtual FCacheOwnerRequest& GetRequest(FCacheRequestIndex Index) = 0;

	/** Returns the batch state for the request at the index in the request table. */
	virtual FCacheBatchRequestState& GetBatchState(FCacheRequestIndex Index) = 0;

	/** Creates a request in the request table and returns it with its index. */
	virtual FCacheOwnerRequest& CreateRequest(
		ECacheStoreRequestType Type,
		const FSharedString& Name,
		const FCacheKey& Key,
		FCacheRequestIndex& OutIndex) = 0;

	/** Assigns the batch that owns the request, before the request starts. */
	virtual void SetRequestBatch(FCacheRequestIndex Index, ICacheBatch& Batch) = 0;

	/** Resolves the request and sends its response at most once. */
	virtual void FinishRequest(FCacheRequestIndex Index, EStatus Status) = 0;

	/** Completes traversal of the resolved request and marks it as read-only. */
	virtual void ReleaseRequest(FCacheRequestIndex Index) = 0;

	/** Completes traversal of the request and resolves it with the status if it has not been resolved. */
	virtual void FinishAndReleaseRequest(FCacheRequestIndex Index, EStatus Status) = 0;

	/** Frees a request in the request table. */
	virtual void FreeRequest(FCacheRequestIndex Index) = 0;

	// Graph API

	virtual FCacheStoreFlagMasks GetFlags() const = 0;

	// Shut Down / Wait API

	virtual bool IsShuttingDown() const = 0;

	// Replay API

	virtual FCacheReplayEpoch GetReplayEpoch() const = 0;

	/** When the current replay epoch matches the captured replay epoch, invokes the visitor under a lock that keeps the replay active. */
	virtual void VisitReplayWriter(
		FCacheReplayEpoch CapturedReplayEpoch,
		TFunctionWithContext<void (ICacheReplayWriter&, const FCacheKeyFilter&, const FCacheMethodFilter&)> Visitor) = 0;

	// Verify API

	virtual FCacheVerifier& GetVerifier() = 0;
};

/** A cache request and response as used by the cache and the batch owning the request. */
class FCacheOwnerRequest : public FCacheRequest
{
public:
	FCacheOwnerRequest(ECacheStoreRequestType Type, const FSharedString& Name, const FCacheKey& Key);

	/** Assigns the op that the next store visit performs. */
	void SetOp(ECacheStoreOp InOp) { Op = InOp; }

	/** Assigns the policy that the next store visit uses. */
	void SetPolicy(FCacheRecordPolicy InPolicy) { Policy = MoveTemp(InPolicy); }

	TArrayView<FValueWithId> EditValues() { return Values; }
	TConstArrayView<FValueWithId> ReadValues() const { return Values; }

	/** Adds a chunk to the request and returns its index. */
	int32 AddChunk(const FValueId& Id, uint64 RawOffset, uint64 RawSize, const FIoHash& RawHash);
};

/**
 * A period in which replay was continuously active or continuously inactive.
 *
 * The epoch advances when replay starts and when it stops, which makes it odd while replay is active.
 */
struct FCacheReplayEpoch
{
	uint32 Value = 0;

	[[nodiscard]] constexpr bool IsActive() const { return (Value & 1) != 0; }
	[[nodiscard]] constexpr FCacheReplayEpoch Next() const { return {Value + 1}; }
	[[nodiscard]] constexpr bool UEOpEquals(const FCacheReplayEpoch Other) const { return Value == Other.Value; }
};

} // UE::DerivedData
