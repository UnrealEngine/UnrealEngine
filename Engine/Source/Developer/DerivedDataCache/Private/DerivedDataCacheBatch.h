// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DerivedDataCacheStore.h"

namespace UE::DerivedData { class ICachePrivate; }

namespace UE::DerivedData
{

class ICacheBatch
{
public:
	virtual ~ICacheBatch() = default;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Additional request state that is private to its batch.
 *
 * Exposed here only to allow it to be store within the overall request state. Do not access from outside of the batch.
 */
struct FCacheBatchRequestState
{
	/** Index of this request within its batch. */
	int32 BatchSlot = INDEX_NONE;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void BeginBatch(ICachePrivate& Cache, TConstArrayView<FCachePutRequest> Requests, IRequestOwner& Owner, FOnCachePutComplete&& OnComplete);
void BeginBatch(ICachePrivate& Cache, TConstArrayView<FCacheGetRequest> Requests, IRequestOwner& Owner, FOnCacheGetComplete&& OnComplete);
void BeginBatch(ICachePrivate& Cache, TConstArrayView<FCachePutValueRequest> Requests, IRequestOwner& Owner, FOnCachePutValueComplete&& OnComplete);
void BeginBatch(ICachePrivate& Cache, TConstArrayView<FCacheGetValueRequest> Requests, IRequestOwner& Owner, FOnCacheGetValueComplete&& OnComplete);
void BeginBatch(ICachePrivate& Cache, TConstArrayView<FCacheGetChunkRequest> Requests, IRequestOwner& Owner, FOnCacheGetChunkComplete&& OnComplete);

} // UE::DerivedData
