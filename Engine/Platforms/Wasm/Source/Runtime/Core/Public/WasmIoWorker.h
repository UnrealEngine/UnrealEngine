// Copyright Epic Games, Inc. All Rights Reserved.
// The page's IO worker: a plain Worker (no wasm instance) running the engine's fetches into the shared memory. A wasm pthread
// would do the same at the cost of a module instance, which WebKit makes large (a copy of the function table per instance).

#pragma once

#include "CoreTypes.h"

namespace UE::WasmIoWorker
{
	/** Starts the IO worker once and waits for it (any thread but the browser main thread); false if it did not start */
	CORE_API bool Start();

	/**
	 * Starts NumRanges HTTP range fetches on the IO worker and returns. Ranges and Dests are GenericPlatformIoDispatcher.cpp's
	 * FRange and FDest arrays; each range's result (1 read, -1 failed) goes to Results, and the last to settle sets *State to 1
	 * and wakes its waiter. A Generation that moved past Expected leaves the destinations alone. False if the worker is not running
	 */
	CORE_API bool FetchRanges(const void* Ranges, int32 NumRanges, const void* Dests, int32* Results, int32* State, const int32* Generation, int32 Expected);

	/**
	 * Reads [Offset, Offset + Length) of the file at Url into Dest through the worker's chunk cache, blocking; bytes read or -errno.
	 * A read the network keeps failing (the connection is gone, not an HTTP error) does not return: the page shows its
	 * lost-connection card instead (UE-413185), raised from this waiting thread. A fetch that got no response while the page's
	 * own URL still answers a HEAD (another origin's CORS refusal) fails as a file error
	 */
	CORE_API int64 ReadFile(const char* Url, uint32 ChunkSize, uint64 Offset, uint64 Length, uint8* Dest);

	/** The size of the file at Url (its first access fetches its first chunks), blocking; -ENOENT when the host has no such file,
	 * -EIO when it cannot be fetched otherwise (never 0: 0 is an empty file); does not return when the connection is gone, as ReadFile */
	CORE_API int64 FileSize(const char* Url, uint32 ChunkSize);
}
