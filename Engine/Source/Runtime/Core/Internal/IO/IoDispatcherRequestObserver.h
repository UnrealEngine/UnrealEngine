// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "IO/IoChunkId.h"

// This header is engine-internal, and there is deliberately no public equivalent. Both
// callbacks run with the dispatcher mid-flight, so an implementation that blocks or
// allocates heavily shows up directly as I/O latency; keeping registration internal means
// the contract has exactly one place to be read and one implementation to get right.

#ifndef UE_WITH_IODISPATCHER_REQUEST_OBSERVER
#	define UE_WITH_IODISPATCHER_REQUEST_OBSERVER (!UE_BUILD_SHIPPING && !UE_BUILD_TEST)
#endif

#if UE_WITH_IODISPATCHER_REQUEST_OBSERVER

/**
 * Engine-internal interface for observing IoStore request lifecycle, for dev-mode tooling
 * that needs to attribute a request to whatever issued it.
 *
 * Implementations own their own thread-safety: OnRequestIssued runs on whichever thread
 * issued the batch and OnRequestCompleted on whichever thread completed it, concurrently.
 * Single-subscriber, mirroring IIoChunkMetadataSink.
 */
class IIoDispatcherRequestObserver
{
public:
	virtual ~IIoDispatcherRequestObserver() = default;

	/**
	 * Called as a request is enqueued, before it is handed to a backend. Runs on the thread
	 * that issued the request, which is what makes capturing the caller here meaningful.
	 */
	virtual void OnRequestIssued(const FIoChunkId& ChunkId) = 0;

	/**
	 * Called when a request completes, successfully or not, before the request's own callback
	 * runs so an observer can release issue-time state before the consumer sees the result.
	 */
	virtual void OnRequestCompleted(const FIoChunkId& ChunkId) = 0;

	/** Get the registered observer, or nullptr if none. Thread-safe (atomic load). */
	static CORE_API IIoDispatcherRequestObserver* Get();

	/**
	 * Register an observer instance. Pass nullptr to clear.
	 * Register before I/O starts and clear at shutdown when quiescent: reads are lock-free, so
	 * swapping a live instance mid-flight is not supported. Logs a warning if an instance is
	 * already registered (the existing instance is kept; the new one is rejected).
	 */
	static CORE_API void Set(IIoDispatcherRequestObserver* InObserver);
};

#endif // UE_WITH_IODISPATCHER_REQUEST_OBSERVER
