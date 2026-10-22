// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DerivedDataCacheStore.h"

namespace UE::DerivedData { class ICachePrivate; }

namespace UE::DerivedData
{

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

class ICacheBatch
{
public:
	virtual ~ICacheBatch() = default;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void BeginBatch(ICachePrivate& Cache, TConstArrayView<FCachePutRequest> Requests, IRequestOwner& Owner, FOnCachePutComplete&& OnComplete);
void BeginBatch(ICachePrivate& Cache, TConstArrayView<FCacheGetRequest> Requests, IRequestOwner& Owner, FOnCacheGetComplete&& OnComplete);
void BeginBatch(ICachePrivate& Cache, TConstArrayView<FCachePutValueRequest> Requests, IRequestOwner& Owner, FOnCachePutValueComplete&& OnComplete);
void BeginBatch(ICachePrivate& Cache, TConstArrayView<FCacheGetValueRequest> Requests, IRequestOwner& Owner, FOnCacheGetValueComplete&& OnComplete);
void BeginBatch(ICachePrivate& Cache, TConstArrayView<FCacheGetChunkRequest> Requests, IRequestOwner& Owner, FOnCacheGetChunkComplete&& OnComplete);

} // UE::DerivedData
