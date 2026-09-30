// Copyright Epic Games, Inc. All Rights Reserved.

#include "Queries/StagedColumnRegistry.h"

#include <atomic>

#include "Async/ParallelFor.h"
#include "Async/UniqueLock.h"
#include "Elements/Framework/ColumnOperationBuilder.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeRWLock.h"
#include "Mass/EntityUtils.h"
#include "Queries/QueryContextCapabilities/ColumnManagement.h"
#include "Queries/QueryContextCapabilities/ColumnOperations.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "TypedElementDatabaseCommandBuffer.h"
#include "TypedElementDataStorageProfilingMacros.h"

static TAutoConsoleVariable<int32> CVarStagedColumnRegistryBatchThreshold(
	TEXT("TEDS.Feature.StagedColumnRegistry.BatchThreshold"), 8,
	TEXT("Minimum number of pending rows in FStagedColumnRegistry before FlushAll uses batch "
		"composition change. Below this threshold the per-row path is used instead."));

TRACE_DECLARE_INT_COUNTER(COUNTER_StagedColumnRegistry_FlushAllEntries, TEXT("TedsCore/StagedColumnRegistry/FlushAll/Entries"));

namespace UE::Editor::DataStorage::Queries
{
	struct FCompositionKey
	{
		const FMassElementBitSet* ElementsToAdd = nullptr;
		const FMassElementBitSet* ElementsToRemove = nullptr;
		uint32 PrecalculatedHash = 0;

		bool operator==(const FCompositionKey& Other) const
		{
			return *ElementsToAdd == *Other.ElementsToAdd && *ElementsToRemove == *Other.ElementsToRemove;
		}

		friend uint32 GetTypeHash(const FCompositionKey& Key)
		{
			return Key.PrecalculatedHash;
		}
	};

	FStagedColumnRegistry::FStagedColumnEntry::FStagedColumnEntry(RowHandle InRow)
		: Entity(FMassEntityHandle::FromNumber(InRow))
	{
	}

	FStagedColumnRegistry::FStagedColumnEntry& FStagedColumnRegistry::FindOrAddEntry(RowHandle Row)
	{
		// Phase 1: shared read lock. Resolve existing entry to a reference while lock is held.
		// Resolving inside the lock prevents a concurrent Phase 2 Emplace from reallocating the
		// TChunkedArray chunk-pointer table while we read through it.
		{
			UE::TReadScopeLock ReadLock(IndexLock);
			FEntrySet& Set = EntrySets[AcceptingSetIndex];
			if (const int32* ExistingIndex = Set.RowIndex.Find(Row))
			{
				return Set.Entries[*ExistingIndex];
			}
		}

		// Phase 2: exclusive write lock. Insert and resolve new entry (re-check for concurrent insertion).
		UE::TWriteScopeLock WriteLock(IndexLock);
		FEntrySet& Set = EntrySets[AcceptingSetIndex];
		if (const int32* ExistingIndex = Set.RowIndex.Find(Row))
		{
			return Set.Entries[*ExistingIndex];
		}

		int32 NewIndex = Set.ActiveEntries++;
		if (NewIndex < Set.Entries.Num())
		{
			Set.Entries[NewIndex].Reset();
			Set.Entries[NewIndex].Entity = FMassEntityHandle::FromNumber(Row);
		}
		else
		{
			Set.Entries.Emplace(Row);
		}
		Set.RowIndex.Add(Row, NewIndex);
		// Resolve to a reference while WriteLock is still held. Emplace above may have grown
		// the chunk-pointer table, and we must not let another thread do the same concurrently
		// while a caller resolves an index post-lock.
		return Set.Entries[NewIndex];
	}

	void FStagedColumnRegistry::MergeRowOps(RowHandle Row, const FColumnOperationState& OpsToMerge)
	{
		FStagedColumnEntry& Entry = FindOrAddEntry(Row);
		UE::TUniqueLock EntryLock(Entry.Lock);
		ColumnsToBitSets(Entry.ElementsToAdd, OpsToMerge.DataColumns);
		ColumnsToBitSets(Entry.ElementsToAdd, OpsToMerge.ZeroInitColumns);
		ColumnsToBitSets(Entry.ElementsToRemove, OpsToMerge.RemoveColumns);
		// The zero-initialized and removed column types only ever feed the bitsets above, so the entry
		// keeps them in that form alone. Data columns still need their values, so they are kept as a list.
		Entry.OperationFlags |= OpsToMerge.OperationFlags;
		for (const FColumnCreationInfo& Incoming : OpsToMerge.DataColumns)
		{
			FColumnCreationInfo* Existing = Entry.DataColumns.FindByPredicate(
				[ColumnType = Incoming.ColumnType](const FColumnCreationInfo& Info)
				{
					return Info.ColumnType == ColumnType;
				});
			if (Existing)
			{
				*Existing = Incoming;
			}
			else
			{
				Entry.DataColumns.Add(Incoming);
			}
		}
	}

	void FStagedColumnRegistry::MergeRowOps(RowHandle Row, FColumnOperationState&& OpsToMerge)
	{
		FStagedColumnEntry& Entry = FindOrAddEntry(Row);
		UE::TUniqueLock EntryLock(Entry.Lock);
		ColumnsToBitSets(Entry.ElementsToAdd, OpsToMerge.DataColumns);
		ColumnsToBitSets(Entry.ElementsToAdd, OpsToMerge.ZeroInitColumns);
		ColumnsToBitSets(Entry.ElementsToRemove, OpsToMerge.RemoveColumns);
		// The zero-initialized and removed column types only ever feed the bitsets above, so the entry
		// keeps them in that form alone. Data columns still need their values, so they are kept as a list.
		Entry.OperationFlags |= OpsToMerge.OperationFlags;
		for (FColumnCreationInfo& Incoming : OpsToMerge.DataColumns)
		{
			FColumnCreationInfo* Existing = Entry.DataColumns.FindByPredicate(
				[ColumnType = Incoming.ColumnType](const FColumnCreationInfo& Info)
				{
					return Info.ColumnType == ColumnType;
				});
			if (Existing)
			{
				*Existing = MoveTemp(Incoming);
			}
			else
			{
				Entry.DataColumns.Add(MoveTemp(Incoming));
			}
		}
	}

	void FStagedColumnRegistry::FlushAll(FMassEntityManager& EntityManager, Legacy::FCommandBuffer& DeferredCommands)
	{
		// FlushAll is not thread-safe, since it swaps sets and iterates without locks. It runs on the game thread outside
		// phase execution, reached through FEnvironment::FlushDeferred when the outermost call scope closes, at phase
		// finalization and at the end of the update cycle.
		check(IsInGameThread());

		// Remove observers fire synchronously during the composition changes below and may stage further ops. Swapping
		// sets first sends those to the other set, which the flush loop picks up on its next pass.
		FEntrySet& FlushingSet = EntrySets[AcceptingSetIndex];
		AcceptingSetIndex = 1 - AcceptingSetIndex;
		const int32 ActiveEntries = FlushingSet.ActiveEntries;

		if (ActiveEntries == 0)
		{
			return;
		}

		TEDS_EVENT_SCOPE("StagedColumnRegistry::FlushAll");
		TRACE_COUNTER_SET(COUNTER_StagedColumnRegistry_FlushAllEntries, ActiveEntries);

		// A row that is still reserved gets the same treatment as a direct call on a reserved row. Data goes through the row-view
		// overloads because those register it as shared, and a batch scope hands several rows the same secured value.
		auto QueueReservedRow = [&DeferredCommands](FStagedColumnEntry& Entry)
		{
			const RowHandle Row = Entry.Entity.AsNumber();
			if (!Entry.DataColumns.IsEmpty())
			{
				// The data column types are added through the data columns, which leaves the zero-initialized ones.
				FMassElementBitSet ZeroInit = MoveTemp(Entry.ElementsToAdd);
				for (const FColumnCreationInfo& Info : Entry.DataColumns)
				{
					ZeroInit.Remove(Info.ColumnType);
				}
				const FRowHandleArrayView RowView(&Row, 1, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique);
				if (Entry.ElementsToRemove.IsEmpty())
				{
					DeferredCommands.Queue_AddColumnsWithDataCommand(RowView, Entry.DataColumns, MoveTemp(ZeroInit));
				}
				else
				{
					DeferredCommands.Queue_AddRemoveColumnsWithDataCommand(
						RowView, Entry.DataColumns, MoveTemp(ZeroInit), MoveTemp(Entry.ElementsToRemove));
				}
			}
			else if (!Entry.ElementsToAdd.IsEmpty() && !Entry.ElementsToRemove.IsEmpty())
			{
				DeferredCommands.Queue_AddRemoveColumnsCommand(
					TConstArrayView<RowHandle>(&Row, 1), MoveTemp(Entry.ElementsToAdd), MoveTemp(Entry.ElementsToRemove));
			}
			else if (!Entry.ElementsToAdd.IsEmpty())
			{
				DeferredCommands.Queue_AddColumnsCommand(Row, MoveTemp(Entry.ElementsToAdd));
			}
			else if (!Entry.ElementsToRemove.IsEmpty())
			{
				DeferredCommands.Queue_RemoveColumnsCommand(Row, MoveTemp(Entry.ElementsToRemove));
			}
		};

		if (ActiveEntries < CVarStagedColumnRegistryBatchThreshold.GetValueOnGameThread())
		{
			// One lock for the whole loop, so observers see the same state here as on the batch path below
			// rather than firing between rows.
			TSharedRef<FMassObserverManager::FObserverLock> ObserverLock = EntityManager.GetOrMakeObserversLock();
			for (int32 Index = 0; Index < ActiveEntries; ++Index)
			{
				FStagedColumnEntry& Entry = FlushingSet.Entries[Index];
				if (EntityManager.IsEntityActive(Entry.Entity))
				{
					FColumnManagementContextCapability::ApplyColumnOps(EntityManager, Entry.Entity.AsNumber(),
						Entry.DataColumns, MoveTemp(Entry.ElementsToAdd), MoveTemp(Entry.ElementsToRemove));
				}
				else if (EntityManager.IsEntityValid(Entry.Entity))
				{
					QueueReservedRow(Entry);
				}
				Entry.Reset();
			}
			FlushingSet.Reset();
			return;
		}

		// Group entries by composition change signature so each table transition fires once per group.
		// FCompositionKey holds pointers into Entries (stable during flush) to avoid copying bitsets on lookup.
		using GroupMapTable = TMap<FCompositionKey, TArray<FStagedColumnEntry*, TInlineAllocator<32>>>;
		GroupMapTable GroupMap;

		{
			TArray<GroupMapTable> ThreadLocalGroupMaps;
			std::atomic<bool> bHasReservedRows = false;
			ParallelForWithTaskContext(TEXT("FStagedColumnRegistry::FlushAll: Distributed hash calculations"), ThreadLocalGroupMaps, ActiveEntries, 64,
				[&FlushingSet, &EntityManager, &bHasReservedRows](GroupMapTable& GroupMap, int32 Index)
				{
					FStagedColumnEntry& Entry = FlushingSet.Entries[Index];
					if (EntityManager.IsEntityActive(Entry.Entity))
					{
						uint32 ElementsHash = HashCombineFast(GetTypeHash(Entry.ElementsToAdd), GetTypeHash(Entry.ElementsToRemove));
						GroupMap.FindOrAdd(FCompositionKey
							{
								&Entry.ElementsToAdd,
								&Entry.ElementsToRemove,
								ElementsHash
							}).Add(&Entry);
					}
					else if (EntityManager.IsEntityValid(Entry.Entity))
					{
						bHasReservedRows.store(true, std::memory_order_relaxed);
					}
				});
			for (GroupMapTable& ThreadLocalGroup : ThreadLocalGroupMaps)
			{
				for (TPair<FCompositionKey, TArray<FStagedColumnEntry*, TInlineAllocator<32>>>& Pair : ThreadLocalGroup)
				{
					GroupMap.FindOrAdd(Pair.Key).Append(MoveTemp(Pair.Value));
				}
			}

			// The command buffer isn't thread-safe, so reserved rows are queued here rather than inside the parallel pass.
			if (bHasReservedRows.load(std::memory_order_relaxed))
			{
				for (int32 Index = 0; Index < ActiveEntries; ++Index)
				{
					FStagedColumnEntry& Entry = FlushingSet.Entries[Index];
					if (!EntityManager.IsEntityActive(Entry.Entity) && EntityManager.IsEntityValid(Entry.Entity))
					{
						QueueReservedRow(Entry);
					}
				}
			}
		}

		TSharedRef<FMassObserverManager::FObserverLock> ObserverLock = EntityManager.GetOrMakeObserversLock();

		TArray<FMassEntityHandle, TInlineAllocator<32>> EntityHandles;
		TArray<FMassArchetypeEntityCollection> EntityCollections;
		for (TPair<FCompositionKey, TArray<FStagedColumnEntry*, TInlineAllocator<32>>>& GroupPair : GroupMap)
		{
			EntityHandles.Reset();
			EntityCollections.Reset();

			const FCompositionKey& Key = GroupPair.Key;
			TArray<FStagedColumnEntry*, TInlineAllocator<32>>& GroupEntries = GroupPair.Value;

			EntityHandles.Reserve(GroupEntries.Num());
			for (FStagedColumnEntry* Entry : GroupEntries)
			{
				EntityHandles.Add(Entry->Entity);
			}

			UE::Mass::Utils::CreateEntityCollections(EntityManager, EntityHandles, FMassArchetypeEntityCollection::NoDuplicates, EntityCollections);
			EntityManager.BatchChangeCompositionForEntities(EntityCollections, *Key.ElementsToAdd, *Key.ElementsToRemove);
		}

		ParallelFor(TEXT("FStagedColumnRegistry::FlushAll: Data init and entry reset"), ActiveEntries, 64,
			[&FlushingSet, &EntityManager](int32 Index)
			{
				FStagedColumnEntry& Entry = FlushingSet.Entries[Index];
				if (EnumHasAnyFlags(Entry.OperationFlags, EColumnOperationFlags::HasData) &&
					EntityManager.IsEntityActive(Entry.Entity))
				{
					InitializeFragmentData(EntityManager, Entry.Entity, Entry.DataColumns);
				}
				// Reset while the entry is hot in cache rather than in a separate Reset() pass.
				Entry.Reset();
			}, EParallelForFlags::Unbalanced);
		// Unbalanced because entries without data skip InitializeFragmentData, making those tasks
		// much faster than tasks that need to write fragment memory.

		FlushingSet.Reset();
	}

	bool FStagedColumnRegistry::IsEmpty() const
	{
		return EntrySets[AcceptingSetIndex].ActiveEntries == 0;
	}

	void FStagedColumnRegistry::FStagedColumnEntry::Reset()
	{
		DataColumns.Reset();
		OperationFlags = EColumnOperationFlags::None;
		ElementsToAdd.Reset();
		ElementsToRemove.Reset();
		Entity = {};
	}

	void FStagedColumnRegistry::FEntrySet::Reset()
	{
		ActiveEntries = 0;
		RowIndex.Reset();
	}

} // namespace UE::Editor::DataStorage::Queries
