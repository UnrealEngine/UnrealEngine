// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "IO/IoChunkId.h"

// This header is engine-internal. The public free function in
// Core/Public/IO/IoStoreChunkLifecycle.h forwards to whatever sink is currently
// registered via Set(). Backends (HTTP, file, …) should call the public free
// function on chunk completion; only an implementer (typically a plugin)
// should include this header.

/**
 * Engine-internal interface for chunk lifecycle notifications.
 *
 * Deliberately generic — the sink subscribes to "this chunk's I/O is finished"
 * without the producer naming what it wants to do with that information (free
 * cached metadata, update analytics, etc.). Keeps metadata-system specifics
 * out of low-level dispatcher code.
 *
 * Single-subscriber to mirror IIoChunkMetadataSink. If a future use case
 * needs multiple subscribers, lift this to a multicast delegate with
 * thread-safe add/remove.
 */
class IIoChunkLifecycleSink
{
public:
	virtual ~IIoChunkLifecycleSink() = default;

	/**
	 * Called once per chunk after its I/O is finalized (success, error, or
	 * cancellation — the producer does not distinguish; subscribers that need
	 * to differentiate should track state separately). Fired on whichever
	 * thread completed the I/O — implementations must be thread-safe.
	 */
	virtual void OnChunkCompleted(const FIoChunkId& ChunkId) = 0;

	/** Get the registered sink, or nullptr if none. Thread-safe (atomic load). */
	static CORE_API IIoChunkLifecycleSink* Get();

	/**
	 * Register a sink instance. Pass nullptr to clear.
	 * Logs a warning if called when another instance is already registered
	 * (the existing instance is kept; the new one is rejected).
	 */
	static CORE_API void Set(IIoChunkLifecycleSink* InSink);
};
