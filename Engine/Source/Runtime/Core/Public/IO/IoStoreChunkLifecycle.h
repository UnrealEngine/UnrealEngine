// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "IO/IoChunkId.h"

/**
 * Public producer API for chunk lifecycle notifications.
 *
 * I/O backends (HTTP, file, future) call NotifyChunkCompleted once per chunk
 * after its I/O is finalized. The notification is a generic "this chunk's
 * I/O is finished" signal — the backend does not need to know whether any
 * subscriber exists or what it does with the signal (free cached metadata,
 * record analytics, etc.).
 *
 * If no sink is registered (Core/Internal/IO/IoChunkLifecycleSink.h), the
 * call is a silent no-op.
 */

namespace UE::IoStore
{
	/**
	 * Notify that a chunk's I/O has completed (success, error, or cancellation).
	 * Forwards to the registered lifecycle sink; no-op if none is registered.
	 * Thread-safe.
	 */
	CORE_API void NotifyChunkCompleted(const FIoChunkId& ChunkId);
}
