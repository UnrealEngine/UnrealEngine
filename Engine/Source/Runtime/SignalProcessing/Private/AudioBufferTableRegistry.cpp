// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioBufferTableRegistry.h"

#include "Containers/AllowShrinking.h"
#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Misc/ScopeLock.h"
#include "Misc/CoreMiscDefines.h"

#include <atomic>

#define UE_AUDIO_BUFFER_TABLE_REGISTRY_BLOCKS 0

#ifndef UE_AUDIO_BUFFER_TABLE_REGISTRY
	#define UE_AUDIO_BUFFER_TABLE_REGISTRY UE_AUDIO_BUFFER_TABLE_REGISTRY_BLOCKS
#endif

namespace Audio::AudioBufferTableRegistry
{
#if UE_AUDIO_BUFFER_TABLE_REGISTRY == UE_AUDIO_BUFFER_TABLE_REGISTRY_BLOCKS

	/**
	 * An id is a slot index in the high 32 bits and an occupancy generation in the low 32.
	 *
	 * Slots have to be reused - an id space that only ever grows would grow with every graph instance ever
	 * played, which over a session is a leak - and the generation is what makes reuse safe. Without it a
	 * handle outliving its table would resolve into whichever table took the slot next, where its row index
	 * and row generation could match by accident.
	 *
	 * Occupied generations are odd and vacated ones even, so the unbound id (zero) is rejected by the same
	 * compare as a malformed one, and a reader can tell "between occupants" from "still mine" without a
	 * second field.
	 */
	static constexpr int32 EntriesInFirstBlock = 1024;

	/**
	 * Block k holds twice what block k-1 did, so 22 of them span the whole int32 slot space and the ceiling
	 * stops being a number anyone has to justify. Long before the count matters the blocks themselves stop
	 * fitting in memory, and that is an ordinary out-of-memory rather than something to degrade around.
	 */
	static constexpr int32 MaxBlocks = 22;

	struct FEntry
	{
		std::atomic<FAudioBufferTable*> Table { nullptr };
		std::atomic<uint32> Generation { 0 };
	};

	/**
	 * Blocks are allocated on first use and deliberately never freed, so an entry's address is fixed for
	 * the life of the process.
	 *
	 * That is the property the read path is built on. Tables are constructed and destroyed on the game and
	 * audio threads while graphs resolve handles on their own render threads, so a single growing array
	 * would reallocate under a reader and hand it a torn pointer. Fixed addresses plus per-entry atomics
	 * make the read a handful of loads with no lock at all, which is what lets it run per access.
	 */
	static std::atomic<FEntry*> GBlocks[MaxBlocks];

	/**
	 * Registration happens once per graph instance, so it can afford a lock. Resolving cannot, and takes none.
	 *
	 * Leaked on purpose, like the blocks: a table outliving static destruction would otherwise unregister
	 * itself through a destroyed lock and a destroyed array, which is a teardown crash nobody can read.
	 */
	struct FRegistrationState
	{
		FCriticalSection Lock;
		TArray<int32> VacantSlots;
		int32 NumSlotsUsed = 0;
	};

	[[nodiscard]] static FRegistrationState& GetRegistrationState()
	{
		static FRegistrationState* State = new FRegistrationState();
		return *State;
	}

	/** Which block a slot lives in, and how far into it. Slot 0 starts block 0, slot 1024 starts block 1. */
	static void SplitSlot(const uint32 InSlot, int32& OutBlock, int32& OutIndexInBlock)
	{
		const uint32 BlocksWorth = (InSlot / EntriesInFirstBlock) + 1;
		OutBlock = FMath::FloorLog2(BlocksWorth);

		// Unsigned throughout, because Find sanitizes arbitrary ids: the top 1024 slots put this at
		// 1024 * (2^22 - 1), which is past int32 and would be undefined before the caller's bound check.
		OutIndexInBlock = static_cast<int32>(InSlot - static_cast<uint32>(EntriesInFirstBlock) * ((1u << OutBlock) - 1u));
	}

	[[nodiscard]] static FEntry* FindEntry(const uint32 InSlot)
	{
		int32 Block = 0;
		int32 IndexInBlock = 0;
		SplitSlot(InSlot, Block, IndexInBlock);

		if (Block >= MaxBlocks)
		{
			return nullptr;
		}

		FEntry* Entries = GBlocks[Block].load(std::memory_order_acquire);
		return Entries != nullptr ? &Entries[IndexInBlock] : nullptr;
	}

	FAudioBufferTable* Find(const uint64 InTableId)
	{
		const uint32 Generation = static_cast<uint32>(InTableId);
		if ((Generation & 1) == 0)
		{
			return nullptr;
		}

		FEntry* Entry = FindEntry(static_cast<uint32>(InTableId >> 32));
		if (Entry == nullptr || Entry->Generation.load(std::memory_order_acquire) != Generation)
		{
			return nullptr;
		}

		FAudioBufferTable* Table = Entry->Table.load(std::memory_order_acquire);

		// Read again: the slot could have been vacated and taken by another table between the compare
		// above and the load. Both reads agreeing is what says the pointer belongs to this id.
		return Entry->Generation.load(std::memory_order_acquire) == Generation ? Table : nullptr;
	}

	uint64 Register(FAudioBufferTable* InTable)
	{
		FRegistrationState& State = GetRegistrationState();
		FScopeLock Lock(&State.Lock);

		int32 Slot = INDEX_NONE;
		if (!State.VacantSlots.IsEmpty())
		{
			Slot = State.VacantSlots.Pop(EAllowShrinking::No);
		}
		else
		{
			// ensure rather than check, because check is compiled out of shipping and running past the end
			// of the block table would be a silent out-of-bounds write. Returning zero degrades instead.
			if (!ensureMsgf(State.NumSlotsUsed < MAX_int32, TEXT("Audio buffer table slots exhausted.")))
			{
				return 0;
			}
			Slot = State.NumSlotsUsed++;
		}

		int32 Block = 0;
		int32 IndexInBlock = 0;
		SplitSlot(static_cast<uint32>(Slot), Block, IndexInBlock);
		if (!ensureMsgf(Block < MaxBlocks, TEXT("Audio buffer table slot %d is beyond the block table."), Slot))
		{
			return 0;
		}

		FEntry* Entries = GBlocks[Block].load(std::memory_order_relaxed);
		if (Entries == nullptr)
		{
			// Widened first: the last block is 1024 << 21, which in int32 is the sign bit and undefined.
			Entries = new FEntry[static_cast<SIZE_T>(EntriesInFirstBlock) << Block];
			GBlocks[Block].store(Entries, std::memory_order_release);
		}

		FEntry& Entry = Entries[IndexInBlock];
		Entry.Table.store(InTable, std::memory_order_relaxed);

		const uint32 Generation = Entry.Generation.load(std::memory_order_relaxed) + 1;
		check((Generation & 1) == 1);

		// Stored last and with a release, so a reader that sees this generation also sees the pointer.
		Entry.Generation.store(Generation, std::memory_order_release);

		return (static_cast<uint64>(Slot) << 32) | Generation;
	}

	void Unregister(const uint64 InTableId)
	{
		if (InTableId == 0)
		{
			return;
		}

		FRegistrationState& State = GetRegistrationState();
		FScopeLock Lock(&State.Lock);

		const uint32 Slot = static_cast<uint32>(InTableId >> 32);
		FEntry* Entry = FindEntry(Slot);
		check(Entry != nullptr);
		check(Entry->Generation.load(std::memory_order_relaxed) == static_cast<uint32>(InTableId));

		// Vacated before the pointer is cleared, so there is no window in which the slot still claims this
		// id but has nothing to hand back.
		Entry->Generation.store(static_cast<uint32>(InTableId) + 1, std::memory_order_release);
		Entry->Table.store(nullptr, std::memory_order_relaxed);

		State.VacantSlots.Add(static_cast<int32>(Slot));
	}

#else
	#error "Unknown UE_AUDIO_BUFFER_TABLE_REGISTRY."
#endif
}

#undef UE_AUDIO_BUFFER_TABLE_REGISTRY_BLOCKS
