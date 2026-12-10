// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header directly.
// The entity stream's limits and tuning: each value independent of the others, defined once. What follows from them is derived
// where it is used. And ParallelForWork, which shares a pass out from MinParallelWork.

#include "Async/ParallelFor.h"
#include "Async/TaskGraphInterfaces.h"
#include "CoreTypes.h"
#include "Misc/App.h"
#include <type_traits>

namespace UE::StateStream::Private
{
	//~ Limits

	/** Component types an entity stream holds at most: the tables indexed by component type id are this size */
	inline constexpr int32 MaxTickComponentTypes = 256;

	/** Retained ticks from which a stream is checked at each close (see FStateStreamManager::CheckRetainedTicks): not a cap, a
	 *  stalled consumer is warned about and its ticks kept. A consumer running every frame retains single digits. */
	inline constexpr int32 RetainedTicksWarning = 200;

	/** Reclaimed ticks the producer keeps for reuse */
	inline constexpr int32 MaxPooledTicks = 8;

	//~ Entity tables

	/** Bits per word of bits, as a shift: words of page bits (pages written, pages held), of free chunks */
	inline constexpr int32 WordShift = 6;
	inline constexpr int32 WordBits = 1 << WordShift;

	//~ Values (see ValuePageSnapshot.h and ProducerComponentState.h)

	/** Entities per value page, as a shift: 64 entities, one word of entity bits */
	inline constexpr int32 ValuePageShift = WordShift;

	/** A component type opting out of its values' destruction as their use ends: one declaring
	 *  `static constexpr bool bKeepsValues = true;`, whose values hold memory (a bone array). The stream's arrays keep such
	 *  values constructed from one use to the next, a value written over keeping its memory, and destroy them only as they
	 *  free the memory. Any other type's values are destroyed as their use ends. A kept type whose values hold references too
	 *  (a display list's pins) declares `void ReleaseKeptValue();` (see CReleasesKeptValues). */
	template<typename ValueType>
	concept CKeepsValueMemory = requires { requires ValueType::bKeepsValues; };

	/** A kept type releasing its values' references as their use ends, where any other type's value is destroyed: its
	 *  ReleaseKeptValue lets go of the references and keeps the memory, which an overwrite then hands back. Its destructor
	 *  releases them too, as the arrays free a kept value's memory by destroying it, so it is never trivially destructible:
	 *  a value is then always constructed, unwritten values included. */
	template<typename ValueType>
	concept CReleasesKeptValues = CKeepsValueMemory<ValueType> && requires(ValueType& Value) { Value.ReleaseKeptValue(); };

	/** The NumValues values from Values released as their use ends (see CReleasesKeptValues): nothing for any other type */
	template<typename ValueType>
	FORCEINLINE void ReleaseKeptValues(ValueType* Values, const int32 NumValues)
	{
		if constexpr (CReleasesKeptValues<ValueType>)
		{
			static_assert(!std::is_trivially_destructible_v<ValueType>,
				"A kept type with ReleaseKeptValue releases its references in its destructor too: the arrays destroy the values they free");
			for (int32 ValueIndex = 0; ValueIndex < NumValues; ++ValueIndex)
			{
				Values[ValueIndex].ReleaseKeptValue();
			}
		}
	}

	/** Frames over which a consumer's lists keep the capacity the busiest frame needed */
	inline constexpr int32 IdleTrimCycles = 8;

	/** Capacity below which an array emptied for reuse keeps its allocation, and how many times what it held and is about to
	 *  hold it keeps at most above that: a one-off spike (the frame that spawned the world) does not pin its peak for good */
	inline constexpr int32 MinTrimmedCapacity = 1024;
	inline constexpr int32 MaxTrimmedSlack = 4;

	//~ Prefetch and work sharing

	/** Writes a batch of entity ids looks up ahead: their ids prefetched, so the cache misses overlap */
	inline constexpr int32 WritePrefetchDistance = 16;

	/** A page's view the open tick writes in place is prefetched for write by its first writer: whole up to this many bytes
	 *  (32 transforms: short views are scattered, which the hardware prefetcher does not follow), else its first lines only
	 *  (written in order, the hardware prefetcher streams the rest: prefetching it all measured slower) */
	inline constexpr SIZE_T PrefetchedViewBytes = 3 * 1024;
	inline constexpr int32 PrefetchedViewLines = 16;

	/** Work (values) from which a pass is shared out between workers: below it, waking them costs more than they save */
	inline constexpr int32 MinParallelWork = 16 * 1024;

	/** The producer's close goes to workers from this many bytes of values to copy, or this many pages written by several
	 *  threads (their lines held by other cores): below both, one thread is faster */
	inline constexpr SIZE_T ParallelCloseBytes = 4 * 1024 * 1024;
	inline constexpr int32 ParallelSharedPages = 2048;

	/** Work, in values, of reading one thread's bits of one page as the tick closes */
	inline constexpr int32 PageBitsWork = 16;

	/** Function(int32 Index) for Num items, apart from one another on workers given enough Work (values) to share out: below
	 *  it, waking the workers costs more than they save */
	template<typename FunctionType>
	void ParallelForWork(const int32 Num, const int32 Work, const FunctionType& Function)
	{
		if (Num > 1 && Work >= MinParallelWork && FTaskGraphInterface::IsRunning() && FApp::ShouldUseThreadingForPerformance())
		{
			ParallelFor(Num, Function);
		}
		else
		{
			for (int32 Index = 0; Index < Num; ++Index)
			{
				Function(Index);
			}
		}
	}
}
