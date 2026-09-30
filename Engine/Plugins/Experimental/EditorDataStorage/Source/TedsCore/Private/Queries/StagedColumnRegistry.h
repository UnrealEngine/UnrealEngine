// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Mutex.h"
#include "Containers/ChunkedArray.h"
#include "Containers/Map.h"
#include "DataStorage/CommonTypes.h"
#include "Elements/Framework/ColumnOperationBuilder.h"
#include "HAL/CriticalSection.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/EntityHandle.h"

struct FMassEntityManager;

namespace UE::Editor::DataStorage::Legacy
{
	class FCommandBuffer;
}

namespace UE::Editor::DataStorage::Queries
{
	/**
	 * Accumulates per-row column operation states across processor invocations within a phase.
	 *
	 * Processors use CreateStagedBuilderScope (on the ColumnManagement capability) to get a
	 * FBuilderScope or FBatchBuilderScope. When the scope destructs it calls MergeRowOps to
	 * submit the accumulated ops. The registry is flushed and reset at every flush point: phase
	 * completion for processors, and the end of the outermost call for the direct API.
	 *
	 * Thread safety model (MergeRowOps):
	 *   Phase 1: shared read lock on IndexLock to look up an existing entry. Returns a
	 *             FStagedColumnEntry& resolved while the lock is held.
	 *   Phase 2: exclusive write lock on IndexLock (only when the row is new) to insert and
	 *             return the entry. Re-checks inside the write lock to handle the race between
	 *             Phase 1 and Phase 2. The reference is resolved before the lock releases so
	 *             no caller ever reads through the TChunkedArray chunk-pointer table without
	 *             holding IndexLock, which prevents a concurrent Emplace from reallocating
	 *             that table while the caller reads it.
	 *   Phase 3: per-entry UE::FMutex to merge ops. No map lock is held at this point.
	 *             Entries live in a TChunkedArray so their addresses are stable even as the
	 *             array grows; the reference captured in Phase 1/2 remains valid indefinitely.
	 *
	 * Flush-time iteration is single-threaded (called outside phase execution). Entries live in two sets so a flush can
	 * take the set it drains while merges made during the flush, for example by observers, go into the other one.
	 */
	class FStagedColumnRegistry
	{
	public:
		FStagedColumnRegistry() = default;

		/** Copies the provided ops into the per-row entry for Row. Thread-safe. */
		void MergeRowOps(RowHandle Row, const FColumnOperationState& OpsToMerge);
		/** Moves the provided ops into the per-row entry for Row. Thread-safe. */
		void MergeRowOps(RowHandle Row, FColumnOperationState&& OpsToMerge);

		/** Returns true if there are no pending ops. Not thread-safe. */
		bool IsEmpty() const;

		/**
		 * Applies all pending per-row ops directly to Mass and resets the registry. Rows that are still reserved are queued on
		 * DeferredCommands instead, the same as a direct column operation on a reserved row. Not thread-safe.
		 */
		void FlushAll(FMassEntityManager& EntityManager, Legacy::FCommandBuffer& DeferredCommands);

	private:
		struct FStagedColumnEntry
		{
			FStagedColumnEntry() = default;
			explicit FStagedColumnEntry(RowHandle InRow);

			void Reset();

			TArray<FColumnCreationInfo, TInlineAllocator<8>> DataColumns;
			FMassElementBitSet ElementsToAdd;
			FMassElementBitSet ElementsToRemove;
			FMassEntityHandle Entity;
			EColumnOperationFlags OperationFlags = EColumnOperationFlags::None;
			UE::FMutex Lock;
		};

		struct FEntrySet
		{
			/** Forgets every entry while keeping the storage for reuse. */
			void Reset();

			TMap<RowHandle, int32> RowIndex;
			int32 ActiveEntries = 0;
			TChunkedArray<FStagedColumnEntry> Entries;
		};

		FStagedColumnEntry& FindOrAddEntry(RowHandle Row);

		mutable FRWLock IndexLock;
		FEntrySet EntrySets[2];
		/** The set merges go into. Only changed by FlushAll, which never runs alongside a merge. */
		int32 AcceptingSetIndex = 0;
	};

} // namespace UE::Editor::DataStorage::Queries
