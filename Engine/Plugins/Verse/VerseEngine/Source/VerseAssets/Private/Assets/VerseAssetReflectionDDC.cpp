// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseAssetReflectionDDC.h"
#include "Assets/VerseAssetReflectionCache.h"

#if WITH_VERSE_COMPILER

#include "Compression/CompressedBuffer.h"
#include "Containers/Array.h"

#if WITH_EDITORONLY_DATA
#include "Async/Async.h"
#include "Async/Future.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCacheKeyBuilder.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataValue.h"
#include "HAL/CriticalSection.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"
#include "Templates/UniquePtr.h"
#include "UObject/ICookInfo.h"
#include <atomic>
#endif

DEFINE_LOG_CATEGORY_STATIC(LogVerseAssetReflectionDDC, Log, All);

namespace verse::AssetReflectionDDC
{
#if WITH_EDITORONLY_DATA
namespace Private
{
	static UE::DerivedData::FCacheKey MakeCacheKey(const FString& Kind, const FString& ObjectPath, const FIoHash& Key)
	{
		static const UE::DerivedData::FCacheBucket Bucket(ANSITEXTVIEW("VerseAssetReflection"));
		UE::DerivedData::FCacheKeyBuilder KeyBuilder;
		KeyBuilder << Kind;
		KeyBuilder << ObjectPath.ToLower();
		KeyBuilder << Key;
		return KeyBuilder.Build(Bucket);
	}

	struct FPendingPut
	{
		FString ObjectPath;
		UE::DerivedData::FCacheKey Key;
		FSharedBuffer Payload;
	};

	static FCriticalSection GQueueLock;
	static TArray<FPendingPut> GQueue;
	static bool GIsDraining = false;
	// Only the game thread starts drain tasks and waits for them.
	static TFuture<void> GDrainTask;
	static TUniquePtr<UE::DerivedData::FRequestOwner> GPutOwner;
	static std::atomic<bool> GHasPutSinceFlush = false;
	static FDelegateHandle GEnginePreExitHandle;
	static FDelegateHandle GCookFinishedHandle;

	static void Drain(UE::DerivedData::ICache& Cache)
	{
		for (;;)
		{
			TArray<FPendingPut> Batch;
			{
				FScopeLock Lock(&GQueueLock);
				if (GQueue.IsEmpty())
				{
					GIsDraining = false;
					return;
				}
				Swap(Batch, GQueue);
			}

			TArray<UE::DerivedData::FCachePutValueRequest> Requests;
			Requests.Reserve(Batch.Num());
			for (FPendingPut& Put : Batch)
			{
				UE::DerivedData::FCachePutValueRequest& Request = Requests.AddDefaulted_GetRef();
				Request.Name = UE::FSharedString(Put.ObjectPath);
				Request.Key = Put.Key;
				Request.Value = UE::DerivedData::FValue::Compress(Put.Payload);
			}
			// The owner outlives its first request, so every later one has to begin inside a barrier.
			UE::DerivedData::FRequestBarrier Barrier(*GPutOwner);
			GHasPutSinceFlush = true;
			// The module context is checked on replay rather than keyed, so under -DDC-Verify an entry reflected in a changed
			// context reports as changed.
			Cache.PutValue(Requests, *GPutOwner, [](UE::DerivedData::FCachePutValueResponse&& Response)
				{
					UE_CLOGF(Response.Status == UE::DerivedData::EStatus::Error, LogVerseAssetReflectionDDC, Warning,
						"Failed to put the asset reflection of %ls in the DDC.", *Response.Name);
				});
		}
	}
} // namespace Private
#endif // WITH_EDITORONLY_DATA

namespace Private
{
	// A payload is one asset's reflected text, far smaller than this. A larger raw size is a damaged entry, refused before
	// anything is allocated for it.
	constexpr uint64 MaxPayloadRawSize = 64 * 1024 * 1024;

	// FindMany returns an empty batch without editor data, so this is needed in every build.
	class FPayloadBatchImpl final : public FPayloadBatch
	{
	public:
		explicit FPayloadBatchImpl(int32 Num)
		{
			Payloads.SetNum(Num);
		}

		virtual bool IsStored(int32 Index) const override
		{
			return !Payloads[Index].IsNull();
		}

		// Decompressed when asked for, since the pass may not query every asset it fetched.
		virtual FSharedBuffer Get(int32 Index) const override
		{
			const FCompressedBuffer& Payload = Payloads[Index];
			return Payload.GetRawSize() <= MaxPayloadRawSize ? Payload.Decompress() : FSharedBuffer();
		}

		// The request's callbacks set these concurrently, each its own element.
		TArray<FCompressedBuffer> Payloads;
	};
} // namespace Private

void WaitForQueuedPuts()
{
#if WITH_EDITORONLY_DATA
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::AssetReflectionDDC::WaitForQueuedPuts);
	check(IsInGameThread());

	if (Private::GDrainTask.IsValid())
	{
		Private::GDrainTask.Wait();
	}
	if (Private::GPutOwner)
	{
		Private::GPutOwner->Wait();
	}
#endif
}

void Flush()
{
#if WITH_EDITORONLY_DATA
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::AssetReflectionDDC::Flush);
	WaitForQueuedPuts();
	// A put completes once a queryable store has it, and the cache hierarchy writes the later stores, such as a shared
	// one, under its own requests. Those must finish before the process exits for other machines to find the entries.
	if (Private::GHasPutSinceFlush.exchange(false))
	{
		UE::DerivedData::GetCache().WaitForIdle();
	}
#endif
}

void Shutdown()
{
#if WITH_EDITORONLY_DATA
	Flush();
	FCoreDelegates::OnEnginePreExit.Remove(Private::GEnginePreExitHandle);
	UE::Cook::FDelegates::CookFinished.Remove(Private::GCookFinishedHandle);
	Private::GPutOwner.Reset();
#endif
}

TSharedRef<FPayloadBatch> FindMany(TConstArrayView<FLookup> Lookups)
{
	TSharedRef<Private::FPayloadBatchImpl> Batch = MakeShared<Private::FPayloadBatchImpl>(Lookups.Num());
#if WITH_EDITORONLY_DATA
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::AssetReflectionDDC::FindMany);
	check(IsInGameThread());

	UE::DerivedData::ICache* Cache = UE::DerivedData::TryGetCache();
	if (!Cache || Lookups.IsEmpty())
	{
		return Batch;
	}

	TArray<UE::DerivedData::FCacheGetValueRequest> Requests;
	Requests.Reserve(Lookups.Num());
	for (int32 Index = 0; Index < Lookups.Num(); ++Index)
	{
		UE::DerivedData::FCacheGetValueRequest& Request = Requests.AddDefaulted_GetRef();
		Request.Name = UE::FSharedString(Lookups[Index].ObjectPath);
		Request.Key = Private::MakeCacheKey(Lookups[Index].Kind, Lookups[Index].ObjectPath, Lookups[Index].Key);
		Request.UserData = Index;
	}

	UE::DerivedData::FRequestOwner Owner(UE::DerivedData::EPriority::Blocking);
	Private::FPayloadBatchImpl& BatchRef = Batch.Get();
	// Rejecting a corrupt store entry is the DDC backend's job; MaxPayloadRawSize bounds this code's own allocation.
	Cache->GetValue(Requests, Owner, [&BatchRef](UE::DerivedData::FCacheGetValueResponse&& Response)
		{
			if (Response.Status == UE::DerivedData::EStatus::Ok)
			{
				const int32 Index = static_cast<int32>(Response.UserData);
				BatchRef.Payloads[Index] = Response.Value.GetData();
			}
		});
	Owner.Wait();
#endif
	return Batch;
}

void Put(const FString& Kind, const FString& ObjectPath, const FIoHash& Key, FSharedBuffer Payload)
{
#if WITH_EDITORONLY_DATA
	check(IsInGameThread());
	UE::DerivedData::ICache* Cache = UE::DerivedData::TryGetCache();
	if (!Cache)
	{
		return;
	}

	if (!Private::GPutOwner)
	{
		Private::GPutOwner = MakeUnique<UE::DerivedData::FRequestOwner>(UE::DerivedData::EPriority::Normal);
		Private::GEnginePreExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(&Flush);
		// The content worker exits without broadcasting OnEnginePreExit. The cook's own DDC wait comes earlier, so commandlets
		// also put what they queued at the end of each reflection pass.
		Private::GCookFinishedHandle = UE::Cook::FDelegates::CookFinished.AddLambda([](UE::Cook::ICookInfo&) { Flush(); });
	}

	bool bStartDrain = false;
	{
		FScopeLock Lock(&Private::GQueueLock);
		Private::GQueue.Add({ .ObjectPath = ObjectPath, .Key = Private::MakeCacheKey(Kind, ObjectPath, Key), .Payload = MoveTemp(Payload) });
		bStartDrain = !Private::GIsDraining;
		Private::GIsDraining = true;
	}
	if (bStartDrain)
	{
		// The previous drain cleared GIsDraining but may not have returned yet; Flush must still be able to wait for it.
		if (Private::GDrainTask.IsValid())
		{
			Private::GDrainTask.Wait();
		}
		Private::GDrainTask = Async(EAsyncExecution::ThreadPool, [Cache]()
			{
				Private::Drain(*Cache);
			});
	}
#endif
}
} // namespace verse::AssetReflectionDDC

#endif // WITH_VERSE_COMPILER

namespace verse::AssetReflectionCache
{
void Flush()
{
#if WITH_VERSE_COMPILER
	AssetReflectionDDC::Flush();
#endif
}
} // namespace verse::AssetReflectionCache
