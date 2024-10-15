// Copyright Epic Games, Inc. All Rights Reserved.

#include "StorageServerLocalCache.h"
#include "StorageServerConnection.h"
#include "Misc/ScopeLock.h"
#include "Misc/Paths.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CommandLine.h"
#include "ProfilingDebugging/IoStoreTrace.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Modules/ModuleManager.h"

#if !UE_BUILD_SHIPPING && WITH_STORAGESERVER_LOCAL_CACHE

/******************************************************************************************************************************
*                                                                                                                             * 
*  Enable with -ZenLocalCache  + can use  -ZenDropLocalCache to clear the IAS cache on startup.								  *
*                                                                                                                             * 
*******************************************************************************************************************************/

int32 GStorageServerLocalCacheMinDataSizeKB = 0;
static FAutoConsoleVariableRef CVar_StorageServerLocalCacheMinDataSizeKB(
	TEXT("s.StorageServerLocalCache.MinDataSizeKB"),
	GStorageServerLocalCacheMinDataSizeKB,
	TEXT("Minimum data size to store in the cache (KB)")
);

int32 GStorageServerLocalCacheMaxDataSizeKB = -1;
static FAutoConsoleVariableRef CVar_StorageServerLocalCacheMaxDataSizeKB(
	TEXT("s.StorageServerLocalCache.MaxDataSizeKB"),
	GStorageServerLocalCacheMaxDataSizeKB,
	TEXT("Maximum data size to store in the cache (KB). Set to -1 to try and cache everything")
);

namespace
{
	// this is a way to optionally ignore a certain proportion of items from the cache (based on ChunkId hash - not perfect)
	int32 GCachePutMask = 0; //0 -> put all,  1 -> put 1/2, 3 -> put 1/4, 7 -> put 1/8, 15 -> put 1/16

	// disable all cache writes (for testing/debugging)
	bool bCacheIsReadOnly = false;
}

TRACE_DECLARE_INT_COUNTER(ZenCacheHitBytes,         TEXT("ZenClient/LocalCache/MemoryHitBytes"));
TRACE_DECLARE_INT_COUNTER(ZenCacheMaterializeBytes, TEXT("ZenClient/LocalCache/DiskHitBytes"));
TRACE_DECLARE_INT_COUNTER(ZenCacheMissBytes,        TEXT("ZenClient/LocalCache/MissBytes"));
TRACE_DECLARE_INT_COUNTER(ZenCachePutBytes,         TEXT("ZenClient/LocalCache/PutBytes"));

/******************************************************************************************************************************/




FStorageServerLocalCache::FStorageServerLocalCache(FStorageServerConnection& InConnection) 
	: Connection(InConnection)
{
	if (FModuleManager::Get().ModuleExists(TEXT("IoStoreOnDemand")) )
	{
		FCoreDelegates::OnInit.AddLambda([this]()
		{
				if (FPaths::HasProjectPersistentDownloadDir())
				{
					FString CacheDir = FPaths::ProjectPersistentDownloadDir();
					if (!CacheDir.IsEmpty())
					{
						TRACE_CPUPROFILER_EVENT_SCOPE(StorageServerIoDispatcherInitCache);

						UE::IoStore::FIasCacheConfig Config;
						Config.Name = TEXT("zencache");
						Config.DropCache = FParse::Param(FCommandLine::Get(), TEXT("ZenDropLocalCache"));
						Cache = UE::IoStore::MakeIasCache(*CacheDir, Config);

						TRACE_IOSTORE_BACKEND_NAME(this, TEXT("StorageServerCache") );
				
						FIoDispatcher::Get().Mount(AsShared(), 1); //must be higher priority than FStorageServerIoDispatcherBackend
					}
				}
		});
	}
}

void FStorageServerLocalCache::Initialize(TSharedRef<const FIoDispatcherBackendContext> Context) 
{
	BackendContext = Context; 
}


FIoHash FStorageServerLocalCache::GetRequestCacheKey(FIoRequestImpl* Request) const
{
	FIoOffsetAndLength Range(Request->Options.GetOffset(), Request->Options.GetSize());

	FIoHashBuilder HashBuilder;
	HashBuilder.Update(Request->ChunkId.GetData(), Request->ChunkId.GetSize());
	HashBuilder.Update(&Range, sizeof(FIoOffsetAndLength));
	return HashBuilder.Finalize();
}

bool FStorageServerLocalCache::ResolveFromCache(FIoRequestImpl* Request)
{
	// bail out if there's no cache
	if (!Cache.IsValid())
	{
		return false;
	}

	// bail out if we know isn't something that would be in the cache
	uint32 ChunkHash = GetTypeHash(Request->ChunkId);
	if (GCachePutMask > 0 && ((ChunkHash & GCachePutMask) != GCachePutMask))
	{
		return false;
	}

	// see if the chunk is in the cache
	FIoHash Key = GetRequestCacheKey(Request);
	if (!Cache->ContainsChunk(Key))
	{
		return false;
	}

	// helper lambda to set the result buffer
	auto SetRequestResult = [Request, this](FIoBuffer& InBuffer)
	{
		if (Request->Options.GetTargetVa())
		{
			FIoBuffer VaBuffer(FIoBuffer::Wrap, Request->Options.GetTargetVa(), Request->Options.GetSize());
			FMemory::Memcpy(VaBuffer.GetData(), InBuffer.GetData(), InBuffer.GetSize());
			Request->SetResult(VaBuffer);

		}
		else
		{
			Request->SetResult(InBuffer);
		}
	};

	// start processing - first, check the memory cache
	EIoErrorCode ErrorCode = EIoErrorCode::Unknown;
	{
		FIoBuffer Buffer;
		ErrorCode = Cache->Get(Key, Buffer);
		if (ErrorCode == EIoErrorCode::Ok)
		{
			TRACE_IOSTORE_BACKEND_REQUEST_STARTED(Request, this);
			SetRequestResult(Buffer);
			CompletedRequests.Enqueue(Request);
			BackendContext->WakeUpDispatcherThreadDelegate.Execute();
			TRACE_COUNTER_ADD(ZenCacheHitBytes, Buffer.GetSize());
			TRACE_IOSTORE_BACKEND_REQUEST_COMPLETED(Request, Buffer.GetSize());
			return true;
		}
	}

	// FileNotOpen means it is cached on disk - materialize it now
	if (ErrorCode == EIoErrorCode::FileNotOpen)
	{
		TRACE_IOSTORE_BACKEND_REQUEST_STARTED(Request, this);

		struct FPendingMaterialize
		{
			EIoErrorCode ErrorCode;
			FIoBuffer Buffer;
		};
		FPendingMaterialize* PendingMaterialize = new FPendingMaterialize();
		
		UE::Tasks::FTaskEvent MaterializeDone(TEXT("ZenIasCacheMaterializeDone"));
		UE::Tasks::FTask TaskHandle = UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, Request, PendingMaterialize, SetRequestResult = MoveTemp(SetRequestResult)]
		{
			// complete the request
			if (PendingMaterialize->ErrorCode == EIoErrorCode::Ok)
			{
				SetRequestResult(PendingMaterialize->Buffer);
				TRACE_COUNTER_ADD(ZenCacheMaterializeBytes, PendingMaterialize->Buffer.GetSize());
				TRACE_IOSTORE_BACKEND_REQUEST_COMPLETED(Request, PendingMaterialize->Buffer.GetSize());
			}
			else
			{
				Request->SetFailed();
				TRACE_IOSTORE_BACKEND_REQUEST_FAILED(Request);
			}
			CompletedRequests.Enqueue(Request);
			BackendContext->WakeUpDispatcherThreadDelegate.Execute();

			//clean up
			delete PendingMaterialize;
		}, MaterializeDone, UE::Tasks::ETaskPriority::Normal);

		Cache->Materialize(Key, PendingMaterialize->Buffer, PendingMaterialize->ErrorCode, MaterializeDone);
		return true;
	}

	// can't process this request
	return false;
}

void FStorageServerLocalCache::OptionalCacheWrite(FIoRequestImpl* Request, const FIoBuffer& Buffer)
{
	if (Cache.IsValid())
	{
		uint64 BufferSize = Buffer.GetSize();
		TRACE_COUNTER_ADD(ZenCacheMissBytes, BufferSize);

		// bail out if it's read only (for testing only!)
		if (bCacheIsReadOnly)
		{
			return;
		}


		// bail out if this isn't something we're going to be caching
		uint32 ChunkHash = GetTypeHash(Request->ChunkId);
		if (GCachePutMask > 0 && ((ChunkHash & GCachePutMask) != GCachePutMask))
		{
			return;
		}

		// bail out if it's too small
		if (BufferSize < GStorageServerLocalCacheMinDataSizeKB*1024)
		{
			return;
		}

		// bail out if it's too large
		if (GStorageServerLocalCacheMaxDataSizeKB > 0 && BufferSize > GStorageServerLocalCacheMaxDataSizeKB*1024)
		{
			return;
		}

		// take a copy of the buffer and store it in the cache
		FIoBuffer PutBuffer(Buffer.GetSize());
		FMemory::Memcpy(PutBuffer.GetData(), Buffer.GetData(), Buffer.GetSize());

		TRACE_COUNTER_ADD(ZenCachePutBytes, BufferSize);
		Cache->Put(GetRequestCacheKey(Request), PutBuffer);
	}
}

void FStorageServerLocalCache::ResolveIoRequests(FIoRequestList Requests, FIoRequestList& OutUnresolved)
{
	if (Cache.IsValid() && BackendContext->bIsMultiThreaded)
	{
		while (FIoRequestImpl* Request = Requests.PopHead())
		{
			if (ResolveFromCache(Request) == false)
			{
				OutUnresolved.AddTail(Request);
			}
		}
	}
}

FIoRequestImpl* FStorageServerLocalCache::GetCompletedIoRequests()
{
	FIoRequestImpl* Result = nullptr;

	FIoRequestImpl* Item = nullptr;
	while (CompletedRequests.Dequeue(Item))
	{
		Item->NextRequest = Result;
		Result = Item;
	}

	return Result;
}

bool FStorageServerLocalCache::DoesChunkExist(const FIoChunkId& ChunkId) const
{
	return GetSizeForChunk(ChunkId).IsOk();
}

TIoStatusOr<uint64> FStorageServerLocalCache::GetSizeForChunk(const FIoChunkId& ChunkId) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(StorageServerIoDispatcherCacheGetSizeForChunk);
	int64 ChunkSize = Connection.ChunkSizeRequest(ChunkId);
	if (ChunkSize >= 0)
	{
		return ChunkSize;
	}
	else
	{
		return FIoStatus(EIoErrorCode::NotFound);
	}
}

const TCHAR* FStorageServerLocalCache::GetName() const
{
	return TEXT("StorageServerLocalCache");
}


#endif //!UE_BUILD_SHIPPING

