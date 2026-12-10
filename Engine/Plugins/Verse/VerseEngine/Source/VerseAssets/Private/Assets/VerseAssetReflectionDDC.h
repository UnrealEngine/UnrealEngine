// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "IO/IoHash.h"
#include "Memory/SharedBuffer.h"
#include "Templates/SharedPointer.h"

#if WITH_VERSE_COMPILER

/**
 * Per-asset storage for asset reflection in the derived data cache. A value is keyed by its kind, the asset's object path
 * and the caller's cache key, so anything that invalidates a payload must go into the cache key. Payloads are opaque here.
 * Without a DDC nothing is found and nothing is written.
 */
namespace verse::AssetReflectionDDC
{
	struct FLookup
	{
		/** The producer of the entry, such as the reflector; one asset has a separate entry per kind. */
		FString Kind;
		FString ObjectPath;
		FIoHash Key;
	};

	/** Waits until every queued payload has been put in the first store that takes it. Call on the game thread. */
	void WaitForQueuedPuts();

	/** Waits until every queued payload has been put, in every store of the cache hierarchy. Call on the game thread. */
	void Flush();

	/** Flushes, and removes the callbacks that flush at engine exit and when a cook finishes. Call at module shutdown. */
	void Shutdown();

	/** The payloads found for a batch of lookups, by index in the batch. */
	class FPayloadBatch
	{
	public:
		virtual ~FPayloadBatch() = default;

		virtual bool IsStored(int32 Index) const = 0;

		/** The lookup's payload, decompressed on each call. Null if none is stored, or if its size marks it as damaged. */
		virtual FSharedBuffer Get(int32 Index) const = 0;
	};

	/** Fetches the payloads of a batch of lookups in one DDC request and waits for it. Call on the game thread. */
	[[nodiscard]] TSharedRef<FPayloadBatch> FindMany(TConstArrayView<FLookup> Lookups);

	/** Queues a payload to be compressed and put on a pool thread. Call on the game thread. */
	void Put(const FString& Kind, const FString& ObjectPath, const FIoHash& Key, FSharedBuffer Payload);
}

#endif // WITH_VERSE_COMPILER
