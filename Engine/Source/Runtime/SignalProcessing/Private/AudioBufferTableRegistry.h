// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace Audio
{
	class FAudioBufferTable;

	/**
	 * Turns a table id back into a table, so a handle can be resolved from nothing but itself.
	 *
	 * This is the whole reason a buffer needs no table pointer: resolving by id answers correctly on any
	 * thread at any time, including the reads that legitimately happen outside a graph execute, and a
	 * handle whose table is gone gets a null rather than a dead pointer.
	 *
	 * The strategy is selected by UE_AUDIO_BUFFER_TABLE_REGISTRY in AudioBufferTableRegistry.cpp, in the
	 * same shape as UE_AUDIO_BUFFER_ALLOCATOR selects AudioBufferMemory's. It is behind a seam because
	 * how ids map to tables - and what that costs in memory and in read latency - is a question worth
	 * being able to answer differently later without touching the table itself.
	 *
	 * Private to the module. The public face is FAudioBufferTable::Find.
	 */
	namespace AudioBufferTableRegistry
	{
		/**
		 * Publishes a table and returns its id, or zero if no slot could be had.
		 *
		 * Zero is a working answer rather than a failure to handle: an unregistered table is simply never
		 * found, so the buffers that would have drawn rows from it own their storage instead. That is the
		 * behaviour from before the table existed, which makes exhaustion a slowdown rather than a crash.
		 *
		 * Call it once the table is fully built. Registering publishes it to every other thread.
		 */
		[[nodiscard]] uint64 Register(FAudioBufferTable* InTable);

		/** Call before tearing the table down, for the reason Register is called last. Tolerates a zero id. */
		void Unregister(uint64 InTableId);

		/**
		 * The table that owns this id, or null once it has gone.
		 *
		 * Cheap enough to call per access, and it should be: caching the result reintroduces exactly the
		 * staleness it exists to remove. It reports registration rather than ownership, so it does not
		 * keep the table alive - the caller has to be something whose own liveness implies the table's.
		 */
		[[nodiscard]] FAudioBufferTable* Find(uint64 InTableId);
	}
}
