// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoDispatcherBackend.h"

#ifndef WITH_STORAGESERVER_LOCAL_CACHE
	#define WITH_STORAGESERVER_LOCAL_CACHE 0 // disabled by default
#endif

#if !UE_BUILD_SHIPPING && WITH_STORAGESERVER_LOCAL_CACHE
#include "IO/IasCache.h"
#include "Containers/MpscQueue.h"

class FStorageServerConnection;

class FStorageServerLocalCache : public IIoDispatcherBackend, public TSharedFromThis<FStorageServerLocalCache>
{
public:
	FStorageServerLocalCache(FStorageServerConnection& InConnection);
	virtual ~FStorageServerLocalCache() = default;

	bool ResolveFromCache(FIoRequestImpl* Request);
	void OptionalCacheWrite(FIoRequestImpl* Request, const FIoBuffer& Buffer);

private:
	FIoHash GetRequestCacheKey(FIoRequestImpl* Request) const;

	FStorageServerConnection& Connection;
	TUniquePtr<UE::IoStore::IIasCache> Cache;
	TMpscQueue<FIoRequestImpl*> CompletedRequests;
	TSharedPtr<const FIoDispatcherBackendContext> BackendContext;


	// IIoDispatcherBackend implementation
	virtual void Initialize(TSharedRef<const FIoDispatcherBackendContext> Context) override;
	virtual void ResolveIoRequests(FIoRequestList Requests, FIoRequestList& OutUnresolved)  override;
	virtual FIoRequestImpl* GetCompletedIoRequests()  override;
	virtual void CancelIoRequest(FIoRequestImpl* Request)  override {}
	virtual void UpdatePriorityForIoRequest(FIoRequestImpl* Request)  override {}
	virtual bool DoesChunkExist(const FIoChunkId& ChunkId) const  override;
	virtual TIoStatusOr<uint64> GetSizeForChunk(const FIoChunkId& ChunkId) const override;
	virtual TIoStatusOr<FIoMappedRegion> OpenMapped(const FIoChunkId& ChunkId, const FIoReadOptions& Options) override
	{ 
		return FIoStatus(EIoErrorCode::NotFound); 
	}
	virtual const TCHAR* GetName() const override;
};

#endif
