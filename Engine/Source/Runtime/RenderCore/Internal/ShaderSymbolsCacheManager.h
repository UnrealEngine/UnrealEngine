// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Async/EventCount.h"
#include "Compression/CompressedBuffer.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "HAL/CriticalSection.h"
#include "IO/IoHash.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#include <atomic>

struct FShaderSymbolFile;

/**
 * Future-like object for a single symbol file. The shared Contents pointer is populated by the manager's DDC
 * callback before triggering the underlying event, Contents cannot be read until ContentsReady has completed. 
 */
struct FShaderSymbolFetch
{
	TSharedPtr<FCompressedBuffer, ESPMode::ThreadSafe> Contents;
	UE::Tasks::FTask ContentsReady;
};

/**
 * Result of a batched existence check (RequestVerify). Ready fires once every queried record has
 * responded; bAllPresent is false if any record was missing. Used when symbol generation is on but
 * export is off: the bytes aren't needed, only confirmation that the bucket entries still exist, so
 * a missing one can downgrade the owning shader record to a miss and force regeneration. The query
 * also refreshes each entry's GC timer, so it doubles as the keep-alive for the symbol bucket.
 */
struct FShaderSymbolVerify
{
	UE::Tasks::FTask Ready;
	TSharedPtr<std::atomic<bool>, ESPMode::ThreadSafe> bAllPresent;
};

/** Singleton owning the ShaderSymbols DDC bucket. Every shader compilation that produces symbol
 *  files routes the payloads through this manager: Put writes them to the bucket; RequestFetch
 *  returns a shared async handle that fulfills when DDC responds; RequestVerify issues cheap
 *  (SkipData) existence checks that both confirm the records still exist and refresh their GC
 *  timers so they aren't pruned while live shader code results still reference them.
 *
 *  All methods are thread-safe.
 */
class FShaderSymbolsCacheManager
{
public:
	static RENDERCORE_API FShaderSymbolsCacheManager& Get();

	/** 
	 * Issues a DDC put of every file in the input set whose Contents is populated and non-empty.
	 * Skips entries that have already been successfully stored to DDC under the same (Format, Name) key in this session. 
	 */
	RENDERCORE_API void Put(FName Format, TConstArrayView<FShaderSymbolFile> Files);

	/**
	 * Returns a shared async handle for the given (Format, Name) symbol file. Joins an in-flight fetch
	 * for the same key if one exists; otherwise kicks a new DDC get at the given priority. Contents is
	 * populated to an empty FCompressedBuffer on miss.
	 */
	RENDERCORE_API FShaderSymbolFetch RequestFetch(FName Format, const FString& Name, UE::DerivedData::EPriority Priority);

	/**
	 * Issues a batched (SkipData) existence check for the given (Format, Name) pairs, returning a handle
	 * whose bAllPresent reports whether every record still exists. Used when symbol generation is on but
	 * export is off: confirms the bucket entries the owning record references are present (a miss should
	 * downgrade that record) while refreshing their GC timers.
	 */
	RENDERCORE_API FShaderSymbolVerify RequestVerify(FName Format, TConstArrayView<FString> Names, UE::DerivedData::EPriority Priority);

	/*
	 * Block until every in-flight put / fetch / verify issued by this manager has completed. After this,
	 * RequestFetch returns a pre-completed empty result and RequestVerify reports all-present (shutdown
	 * is not the time to force regeneration); Put logs a warning and drops its payloads (a late save whose
	 * symbols readers will then miss signals a shutdown-ordering bug, so it is surfaced not silently ignored).
	 */
	RENDERCORE_API void Drain();

private:
	FShaderSymbolsCacheManager();
	~FShaderSymbolsCacheManager();

	FShaderSymbolsCacheManager(const FShaderSymbolsCacheManager&) = delete;
	FShaderSymbolsCacheManager& operator=(const FShaderSymbolsCacheManager&) = delete;

	// Returns false (no increment) if Drain has begun; callers must skip submission.
	bool IncrementPending(int32 Count = 1);
	void DecrementPending();
	void EvictIfStale(const FIoHash& Key);

	/**
	 * Tracking struct used by the manager for symbol payloads. Uses a TWeakPtr so as to not affect
	 * payload lifetimes (external strong references via TSharedPtr are what keeps payloads alive in memory).
	 * Owner is a weak ref to the in-flight FRequestOwner; the DDC callback closure holds the strong
	 * ref that outlives RequestFetch, so a successful Pin means the operation is still live and
	 * SetPriority is meaningful.
	 */
	struct FLivePayload
	{
		UE::Tasks::FTask Handle;
		TWeakPtr<FCompressedBuffer, ESPMode::ThreadSafe> Contents;
		TWeakPtr<UE::DerivedData::FRequestOwner, ESPMode::ThreadSafe> Owner;
	};

	/*
	* Map of currently-alive symbol payloads. Contents shared ptr is registered with a custom deleter that
	* removes the entry from this map via EvictIfStale if the last TSharedPtr reference to the buffer is released.
	*/ 
	TMap<FIoHash, FLivePayload> LivePayloads;
	FRWLock LivePayloadsLock;

	/**
	 * Set of keys already submitted to Put within this session; gates against redundant puts when
	 * multiple shader jobs produce identical (Format, Name) pairs (note that payloads may differ,
	 * but all will be equivalently useful for debugging purposes, so the "first wins" race is fine).
	 */
	TSet<FIoHash> AlreadyPutKeys;
	FRWLock AlreadyPutKeysLock;

	std::atomic<uint32> PendingRequestCount{ 0 };
	UE::FEventCount AllRequestsDoneEvent;

	/** Atomic flag used to enforce that no new requests can be submitted once Drain is called */
	std::atomic<bool> bDrainStarted{ false };
};

#endif // WITH_EDITOR
