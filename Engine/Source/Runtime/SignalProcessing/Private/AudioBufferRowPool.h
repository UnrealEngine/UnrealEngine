// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/Timespan.h"

/**
 * Address space each row size reserves. Free tells a pooled row, and its list, from where it sits in the reservation; that
 * size's rows past it come from the heap. Lower it where address space is tight.
 */
#ifndef UE_AUDIO_BUFFER_ROW_RESERVE_MB_PER_SIZE
	#if PLATFORM_DESKTOP
		#define UE_AUDIO_BUFFER_ROW_RESERVE_MB_PER_SIZE 64
	#else // !PLATFORM_DESKTOP
		#define UE_AUDIO_BUFFER_ROW_RESERVE_MB_PER_SIZE 16
	#endif // PLATFORM_DESKTOP
#endif // UE_AUDIO_BUFFER_ROW_RESERVE_MB_PER_SIZE

namespace Audio::AudioBufferRowPool
{
	enum class ERowSource : uint8
	{
		/** A slot from the lock-free list for this row size, carving a page when the list is empty. */
		Pool,

		/** FMemory. Free tells it apart from a pooled row. */
		Heap,
	};

	/** Row sizes the pool serves. Rows of any other size come from the heap. */
	inline constexpr int32 MaxRowSizes = 16;

	/** InNumBytes of samples, cache-line aligned for a pooled row and AUDIO_BUFFER_ALIGNMENT for a heap one. Any thread. */
	[[nodiscard]] void* Allocate(const SIZE_T InNumBytes, const ERowSource InSource);

	/** Gives back a row from Allocate, to whichever source it came from. Any thread. */
	void Free(void* InSamples);

	/** The list serving rows of InNumBytes, or INDEX_NONE if the pool serves no more sizes. Any thread; look it up once and keep it. */
	[[nodiscard]] int32 FindSource(const SIZE_T InNumBytes);

	/** Allocate without the size lookup. InNumBytes must be the size InSource was found for. Any thread. */
	[[nodiscard]] void* AllocateFromSource(const int32 InSource, const SIZE_T InNumBytes);

	/** Frees the pages of every row size with no row out, and returns the bytes freed. */
	int64 TrimAll();

	/** Decommits every page with no row out, keeping what the last second or two of demand says returning voices need. Any thread. */
	int64 Reclaim();

	/** Starts a Reclaim on a background task if au.AudioBuffer.RowPool.ReclaimSeconds has passed. Any thread. */
	void ReclaimIfDue();

	/** Waits up to InTimeout for the last Reclaim that ReclaimIfDue started. True once none is running. */
	[[nodiscard]] bool WaitForReclaim(const FTimespan InTimeout);

	/** Page bytes held across every row size, rows in use or free. Cheap enough to read every block. */
	[[nodiscard]] int64 GetPageBytesHeld();

	/** Slot bytes out of the shared lists, rows in use or held by tables. Cheap enough to read every block. */
	[[nodiscard]] int64 GetBytesOut();

	/** Pops and pushes on the shared lists, since the last call. Zero in shipping. */
	[[nodiscard]] uint64 ConsumeSharedOps();

	/** Rows that came from the heap because a reclaim, trim or carve held their list, since the last call. Zero in shipping. */
	[[nodiscard]] uint64 ConsumeHeapFallbacks();

	/** Takes that waited for another thread's carve, since the last call. Zero in shipping. */
	[[nodiscard]] uint64 ConsumeLockWaits();

#if !UE_BUILD_SHIPPING
	/** Reclaims ReclaimIfDue has launched since startup. */
	[[nodiscard]] uint64 GetReclaimLaunchesForTest();

	/** Holds the list serving InNumBytes as a reclaim does, locked with its free slots drained, until called again with false. */
	void HoldAsReclaimForTest(const SIZE_T InNumBytes, const bool bInHold);
#endif // !UE_BUILD_SHIPPING
}
