// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderSymbolsCacheManager.h"

#if WITH_EDITOR

#include "Containers/StringView.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCachePolicy.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataValue.h"
#include "DerivedDataValueId.h"
#include "IO/IoHash.h"
#include "Misc/ScopeRWLock.h"
#include "ShaderCore.h"
#include "ShaderCacheSandbox.h"
#include "ShaderSymbolsCache.h"

// Resolved lazily (function-local static, not at static init) so the sandbox decision reflects
// r.Shaders.CacheSandbox, which is applied after module load.
static UE::DerivedData::FCacheBucket GetShaderSymbolsCacheBucket()
{
	using namespace UE::Shaders::Internal;
	static const UE::DerivedData::FCacheBucket Bucket =
		MakeCacheBucket(ShaderSymbolsBucketName, ShaderSymbolsBucketDisplayName);
	return Bucket;
}

FShaderSymbolsCacheManager& FShaderSymbolsCacheManager::Get()
{
	static FShaderSymbolsCacheManager Instance;
	return Instance;
}

FShaderSymbolsCacheManager::FShaderSymbolsCacheManager() = default;
FShaderSymbolsCacheManager::~FShaderSymbolsCacheManager() = default;

bool FShaderSymbolsCacheManager::IncrementPending(int32 Count)
{
	check(Count > 0);
	// Increment first so a concurrent Drain observes a non-zero count and waits. seq_cst is required
	// on both this store and the flag load below; weaker orderings allow the store and load to be
	// reordered against Drain's symmetric pair, letting both sides miss each other's update.
	const uint32 UCount = static_cast<uint32>(Count);
	PendingRequestCount.fetch_add(UCount, std::memory_order_seq_cst);
	if (bDrainStarted.load(std::memory_order_seq_cst))
	{
		if (PendingRequestCount.fetch_sub(UCount, std::memory_order_acq_rel) == UCount)
		{
			AllRequestsDoneEvent.Notify();
		}
		return false;
	}
	return true;
}

void FShaderSymbolsCacheManager::DecrementPending()
{
	if (PendingRequestCount.fetch_sub(1, std::memory_order_acq_rel) == 1)
	{
		AllRequestsDoneEvent.Notify();
	}
}

void FShaderSymbolsCacheManager::Put(FName Format, TConstArrayView<FShaderSymbolFile> Files)
{
	using namespace UE::DerivedData;
	using namespace UE::Shaders::Internal;

	TArray<FCachePutRequest> Requests;
	Requests.Reserve(Files.Num());

	for (const FShaderSymbolFile& File : Files)
	{
		if (!File.Contents.IsValid() || File.Contents->GetRawSize() == 0)
		{
			continue;
		}

		// AlreadyPutKeys is the "definitely uploaded" set; it's only committed in the put callback
		// on EStatus::Ok. Concurrent callers can race to submit the same key while a put is in
		// flight — DDC puts are idempotent, so the duplicate is wasted bandwidth but not incorrect.
		const FIoHash Key = BuildShaderSymbolCacheKey(Format, File.Name);
		{
			FRWScopeLock ReadLock(AlreadyPutKeysLock, SLT_ReadOnly);
			if (AlreadyPutKeys.Contains(Key))
			{
				continue;
			}
		}

		FCacheRecordBuilder RecordBuilder(FCacheKey{ GetShaderSymbolsCacheBucket(), Key });
		RecordBuilder.AddValue(ShaderSymbolValueId, FValue(*File.Contents));

		Requests.Emplace(
			FCachePutRequest
			{
				{ File.Name },
				RecordBuilder.Build(),
				// Default | SkipData on put skips retrieving conflicting data in the response, but still stores it if an existing value doesn't exist
				ApplyCachePolicy(ECachePolicy::Default | ECachePolicy::SkipData | ECachePolicy::NonDeterministic)
			});
	}

	if (Requests.IsEmpty())
	{
		return;
	}
	if (!IncrementPending(Requests.Num()))
	{
		// Touch/RequestFetch are best-effort lookups and stay silent on the post-drain path, but a
		// dropped Put produces shader records whose symbol names readers will miss on every cook.
		UE_LOGF(LogShaders, Warning, "FShaderSymbolsCacheManager::Put called after Drain (%d symbol payloads dropped).", Requests.Num());
		return;
	}
	FRequestOwner AsyncOwner(EPriority::Low);
	GetCache().Put(Requests, AsyncOwner,
		[this](FCachePutResponse&& Response)
		{
			if (Response.Status == UE::DerivedData::EStatus::Ok)
			{
				FRWScopeLock WriteLock(AlreadyPutKeysLock, SLT_Write);
				AlreadyPutKeys.Add(Response.Record.GetKey().Hash);
			}
			DecrementPending();
		});
	AsyncOwner.KeepAlive();
}

FShaderSymbolFetch FShaderSymbolsCacheManager::RequestFetch(FName Format, const FString& Name, UE::DerivedData::EPriority Priority)
{
	using namespace UE::DerivedData;
	using namespace UE::Shaders::Internal;

	const FIoHash Key = BuildShaderSymbolCacheKey(Format, Name);

	// Hot path: read-only Find + Pin. Multiple shader jobs typically share bytecode-derived
	// symbol filenames so concurrent reads here are common.
	{
		FRWScopeLock ReadLock(LivePayloadsLock, SLT_ReadOnly);
		if (FLivePayload* Existing = LivePayloads.Find(Key))
		{
			if (TSharedPtr<FCompressedBuffer, ESPMode::ThreadSafe> Pinned = Existing->Contents.Pin())
			{
				// Bump the in-flight fetch's priority if ours is higher. Pin failing means the DDC
				// operation already completed and its owner has been released.
				if (auto PinnedOwner = Existing->Owner.Pin(); PinnedOwner && PinnedOwner->GetPriority() < Priority)
				{
					PinnedOwner->SetPriority(Priority);
				}
				return { MoveTemp(Pinned), Existing->Handle };
			}
		}
	}

	// If Drain has begun, don't kick a new fetch. Return a pre-triggered empty result so the
	// consumer's gated task runs immediately and completes.
	if (bDrainStarted.load(std::memory_order_acquire))
	{
		UE::Tasks::FTaskEvent Trigger(TEXT("ShaderSymbolFetchDrained"));
		Trigger.Trigger();
		return { MakeShared<FCompressedBuffer, ESPMode::ThreadSafe>(), Trigger };
	}

	// Cold path: build the new payload outside the lock so other threads can keep reading.
	UE::Tasks::FTaskEvent FetchDoneEvent(TEXT("ShaderSymbolFetch"));
	auto Deleter = [this, Key](FCompressedBuffer* Buffer)
	{
		// Custom deleter: when the last external strong ref to Storage drops, fire EvictIfStale to
		// remove our weak entry from the map before the buffer is destroyed. The manager singleton
		// outlives every payload it hands out, so capturing `this` here is safe.
		EvictIfStale(Key);
		delete Buffer;
	};
	TSharedPtr<FCompressedBuffer, ESPMode::ThreadSafe> Storage(new FCompressedBuffer(), MoveTemp(Deleter));

	// Allocate the owner on the heap via SharedPtr so the map entry can outlive RequestFetch's stack
	// frame and joiners (hot path or cold-path lost-race) can call SetPriority on it.
	TSharedPtr<FRequestOwner, ESPMode::ThreadSafe> AsyncOwner = MakeShared<FRequestOwner, ESPMode::ThreadSafe>(Priority);

	// Re-check under write lock; another thread may have raced ahead. If their entry is still
	// live we use it and discard our locally-built Storage (whose deleter will harmlessly check
	// EvictIfStale, find the other thread's live entry, and not remove it).
	UE::Tasks::FTask Handle;
	{
		FRWScopeLock WriteLock(LivePayloadsLock, SLT_Write);
		if (FLivePayload* Existing = LivePayloads.Find(Key))
		{
			if (TSharedPtr<FCompressedBuffer, ESPMode::ThreadSafe> Pinned = Existing->Contents.Pin())
			{
				// Lost the race; our FetchDoneEvent will never be installed in the map or
				// captured by a DDC callback. Trigger it so its destructor doesn't assert.
				FetchDoneEvent.Trigger();
				if (auto PinnedOwner = Existing->Owner.Pin(); PinnedOwner && PinnedOwner->GetPriority() < Priority)
				{
					PinnedOwner->SetPriority(Priority);
				}
				return { MoveTemp(Pinned), Existing->Handle };
			}
			// Stale entry (deleter hasn't finished evicting yet); Emplace below overwrites it.
		}
		const FLivePayload& Entry = LivePayloads.Emplace(Key, FLivePayload{ FetchDoneEvent, Storage, AsyncOwner });
		Handle = Entry.Handle;
	}

	// Kick off the DDC fetch outside the lock — the entry is already in the map so concurrent
	// RequestFetches will find and Pin our Storage. Drain may have begun between the check above
	// and now; in that case skip the submission and trigger the event so the consumer doesn't hang.
	if (!IncrementPending())
	{
		FetchDoneEvent.Trigger();
		return { MoveTemp(Storage), MoveTemp(Handle) };
	}
	GetCache().Get(
		{
			FCacheGetRequest
			{
				{ Name },
				{ GetShaderSymbolsCacheBucket(), Key },
				ApplyCachePolicy(ECachePolicy::Default)
			}
		},
		*AsyncOwner,
		[this, Storage, FetchDoneEvent, AsyncOwner](FCacheGetResponse&& Response) mutable
		{
			if (Response.Status == EStatus::Ok)
			{
				*Storage = Response.Record.GetValue(ShaderSymbolValueId).GetData();
			}
			FetchDoneEvent.Trigger();
			DecrementPending();
		});
	AsyncOwner->KeepAlive();

	return { MoveTemp(Storage), MoveTemp(Handle) };
}

void FShaderSymbolsCacheManager::EvictIfStale(const FIoHash& Key)
{
	// Pinned must outlive the lock: its deleter re-enters EvictIfStale.
	TSharedPtr<FCompressedBuffer, ESPMode::ThreadSafe> Pinned;
	{
		FRWScopeLock WriteLock(LivePayloadsLock, SLT_Write);
		if (FLivePayload* Entry = LivePayloads.Find(Key))
		{
			Pinned = Entry->Contents.Pin();
			if (!Pinned)
			{
				LivePayloads.Remove(Key);
			}
		}
	}
}

FShaderSymbolVerify FShaderSymbolsCacheManager::RequestVerify(FName Format, TConstArrayView<FString> Names, UE::DerivedData::EPriority Priority)
{
	using namespace UE::DerivedData;
	using namespace UE::Shaders::Internal;

	UE::Tasks::FTaskEvent ReadyEvent(TEXT("ShaderSymbolVerify"));
	TSharedPtr<std::atomic<bool>, ESPMode::ThreadSafe> bAllPresent = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(true);

	TArray<FCacheGetRequest> Requests;
	Requests.Reserve(Names.Num());
	for (const FString& Name : Names)
	{
		const FIoHash Key = BuildShaderSymbolCacheKey(Format, Name);
		Requests.Emplace(
			FCacheGetRequest
			{
				{ Name },
				{ GetShaderSymbolsCacheBucket(), Key },
				ApplyCachePolicy(ECachePolicy::Query | ECachePolicy::SkipData)
			});
	}

	// Nothing to check, or Drain has begun: report all-present so the owning record isn't downgraded.
	if (Requests.IsEmpty() || !IncrementPending(Requests.Num()))
	{
		ReadyEvent.Trigger();
		return { ReadyEvent, MoveTemp(bAllPresent) };
	}

	// One callback fires per request; AND their existence into bAllPresent and trigger Ready on the last.
	TSharedPtr<std::atomic<int32>, ESPMode::ThreadSafe> Remaining = MakeShared<std::atomic<int32>, ESPMode::ThreadSafe>(Requests.Num());
	FRequestOwner AsyncOwner(Priority);
	GetCache().Get(Requests, AsyncOwner,
		[this, bAllPresent, Remaining, ReadyEvent](FCacheGetResponse&& Response) mutable
		{
			if (Response.Status != EStatus::Ok)
			{
				bAllPresent->store(false, std::memory_order_relaxed);
			}
			if (Remaining->fetch_sub(1, std::memory_order_acq_rel) == 1)
			{
				ReadyEvent.Trigger();
			}
			DecrementPending();
		});
	AsyncOwner.KeepAlive();

	return { ReadyEvent, MoveTemp(bAllPresent) };
}

void FShaderSymbolsCacheManager::Drain()
{
	// Block any further IncrementPending calls. With no new requests arriving, the count can only
	// decrease for the rest of this call, so a single PrepareWait + check + Wait is enough.
	// seq_cst on the flag store and count load pairs with IncrementPending; see the comment there.
	bDrainStarted.store(true, std::memory_order_seq_cst);

	const UE::FEventCountToken Token = AllRequestsDoneEvent.PrepareWait();
	if (PendingRequestCount.load(std::memory_order_seq_cst) == 0)
	{
		return;
	}
	AllRequestsDoneEvent.Wait(Token);
}

#endif // WITH_EDITOR
