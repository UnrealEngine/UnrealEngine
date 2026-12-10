// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Entity/EntityStreamConstants.h"
#include "Pow2ChunkedArray.h"
#include "ChunkedBitArray.h"

#include <atomic>

namespace UE::StateStream::Private
{

/** A sparse array of stable elements, whose ids come in chunks of a value page's entities (see ValuePageShift), each bound to one partition
 *  (an entity source type and mobility) when acquired, so a value page holds the entities of one partition. GetPartition is then
 *  a lock-free read of per-chunk data written before any of its ids is published, and a partition's ids fill whole
 *  FChunkedBitArray words. Emptied chunks return to a global pool and can be bound to another partition. */
template<typename T>
class TPartitionedSparseArray
{
public:
	/** Ids per chunk, as a shift: a value page's entities, one word of ValidItems */
	static constexpr uint32 ChunkShift = ValuePageShift;
	static constexpr uint32 ChunkSize = 1u << ChunkShift;
	static_assert(ChunkSize == FChunkedBitArray::BitsPerWord, "A chunk is one word of ValidItems");

	inline TPartitionedSparseArray();

	/** Destructs the live elements */
	inline ~TPartitionedSparseArray();

	/** Allocate a slot from the given partition (0 = default partition) */
	inline uint32 Add(const T& Value, const int32 PartitionId = 0);

	/** Allocate a slot from the given partition, unconstructed, for the caller to construct; OutIndex receives its id */
	inline void* AddUninitialized(uint32& OutIndex, const int32 PartitionId = 0);

	/** Allocate NumSlots slots from a partition under one lock and append their ids to OutIndices. The caller
	 *  constructs each element. */
	inline void AddUninitializedBatch(const int32 NumSlots, const int32 PartitionId, TArray<uint32>& OutIndices);

	/** Allocate a slot from the given partition and construct its element from Args */
	template <typename... ArgsType>
	inline uint32 Emplace(const int32 PartitionId, ArgsType&&... Args);

	/** Destruct an element and free its id */
	inline void RemoveAt(uint32 Index);

	/** RemoveAt for NumIndices ids under one lock: GetIndex(int32) returns each; one not allocated is skipped */
	template<typename IndexFunctionType>
	inline void RemoveAtBatch(const int32 NumIndices, const IndexFunctionType& GetIndex);

	/** The element of an allocated id */
	inline T& operator[](uint32 Index);
	inline const T& operator[](uint32 Index) const;

	/** Number of ids allocated */
	inline uint32 GetUsedCount() const;

	/** Number of slots, allocated or not */
	inline int32 Num() const;

	/** Bytes allocated for the slots and their bookkeeping */
	inline uint64 GetAllocatedSize() const;

	/** Whether the id is allocated */
	inline bool IsValidIndex(const int32 Index) const;

	/** One bit per allocated id. Lock-free readable. */
	inline const FChunkedBitArray& GetValidItems() const;

	/** Partition the id was minted from (lock-free; INDEX_NONE for an unbound/out-of-range chunk) */
	inline int32 GetPartition(const uint32 Index) const;

	/** Chunk-level access for per-partition mask building (chunk c covers ids [c * ChunkSize, (c + 1) * ChunkSize)) */
	inline int32 NumChunks() const;
	inline int32 GetChunkPartition(const int32 ChunkIndex) const;

private:
	/** Storage of one element, laid out as T: constructed while its id is allocated */
	struct alignas(T) FElementStorageSlot
	{
		/** The element */
		uint8 SlotBytes[sizeof(T)];
	};

	/** Per-chunk allocation state - only mutated under FreeListLock */
	struct FChunkInfo
	{
		/** The chunk's freed slots below FreshUsed, a bit per local index: the lowest is handed out first, so ids freed and
		 *  taken again in the same order (a light hidden then shown) come back as they were, whatever order they were freed in */
		uint64 FreedMask = 0;
		/** Bump-allocation watermark: slots [FreshUsed, ChunkSize) have never been constructed */
		uint16 FreshUsed = 0;
		/** Live (constructed, valid) slots in this chunk */
		uint16 LiveCount = 0;
	};

	/** Per-partition allocation state - only accessed under FreeListLock */
	struct FPartitionState
	{
		/** The partition's chunks with a free slot or fresh space, a bit per chunk: the lowest is taken first, so the partition
		 *  hands out its lowest free id, across chunks as within one */
		TArray<uint64> AvailChunkBits;
		/** No word of AvailChunkBits before it has a bit set */
		int32 FirstAvailWord = 0;
		/** The lowest bit of AvailChunkBits, found once and kept until that chunk fills or a lower one gets room: INDEX_NONE
		 *  when not known, so the ids a chunk hands out in a row read it alone */
		int32 LowestAvailChunk = INDEX_NONE;
	};

	/** A partition's state, added on first use. Caller holds FreeListLock. */
	inline FPartitionState& GetPartitionState(const int32 PartitionId);

	/** The partition's lowest chunk with a free slot or fresh space, or INDEX_NONE. Caller holds FreeListLock. */
	inline int32 FindAvailChunk(const int32 PartitionId);

	/** Take the next id of a partition, binding a chunk to it when it has none available. Caller holds FreeListLock and
	 *  publishes the id. */
	inline uint32 AllocateIndexLocked(const int32 PartitionId);

	/** Put back the ids of a chunk set in ChunkBits, whose elements are destroyed already: all but NumItems. Caller holds
	 *  FreeListLock. */
	inline void FreeChunkIds(const uint32 ChunkIndex, const uint64 ChunkBits);

	/** A chunk bound to a partition: an empty one from the global pool, else a fresh one off the tail. Caller holds
	 *  FreeListLock. */
	inline int32 AcquireChunkForPartition(const int32 PartitionId);

	/** Mark a chunk available to its partition. Caller holds FreeListLock. */
	inline void LinkAvail(const int32 PartitionId, const int32 ChunkIndex);

	/** Mark a chunk no longer available to its partition (full, or released to the pool). Caller holds FreeListLock. */
	inline void UnlinkAvail(const int32 PartitionId, const int32 ChunkIndex);

	/** Serializes all allocation/free bookkeeping (chunk binding, available chunks, counters). Readers of
	 *  published data never take it. Mutable so const readers could snapshot coherently if ever needed. */
	mutable UE::FMutex FreeListLock;

	/** Element slots. Grown in whole chunks under the lock (GrowToNum); slots are uninitialized until
	 *  first allocation, and the destructor destructs the live ones. */
	FPow2ChunkedArray<FElementStorageSlot, Pow2BucketCount> Array;

	/** One bit per id: currently allocated. Lock-free readable (pointer-stable), written only under FreeListLock. */
	FChunkedBitArray ValidItems;

	/** Chunk -> partition id (INDEX_NONE = unbound). Written under the lock BEFORE any id of the chunk
	 *  is published, read lock-free by GetPartition. */
	FPow2ChunkedArray<int32, Pow2BucketCount> ChunkPartitions;

	/** Chunk allocation state, parallel to ChunkPartitions */
	FPow2ChunkedArray<FChunkInfo, Pow2BucketCount> ChunkInfos;

	/** Partition states, indexed by partition id (dense small ids) */
	TArray<FPartitionState> Partitions;

	/** Global pool of fully-empty chunks awaiting re-binding, a bit per chunk: the lowest is re-bound first, so ids freed
	 *  together (a despawn) come again in the order they were first handed out, and so do the values they lay out */
	TArray<uint64> FreeChunkBits;

	/** No word of FreeChunkBits before it has a bit set */
	int32 FirstFreeWord = 0;

	/** Number of ids allocated */
	std::atomic<int32> NumItems = 0;
};

template<typename T>
T& TPartitionedSparseArray<T>::operator[](uint32 Index)
{
	return *reinterpret_cast<T*>(Array[Index].SlotBytes);
}

template<typename T>
const T& TPartitionedSparseArray<T>::operator[](uint32 Index) const
{
	return *reinterpret_cast<const T*>(Array[Index].SlotBytes);
}

template<typename T>
uint32 TPartitionedSparseArray<T>::GetUsedCount() const
{
	return static_cast<uint32>(NumItems.load());
}

template<typename T>
int32 TPartitionedSparseArray<T>::Num() const
{
	return Array.Num();
}

template<typename T>
uint64 TPartitionedSparseArray<T>::GetAllocatedSize() const
{
	uint64 PartitionBytes = Partitions.GetAllocatedSize();
	for (const FPartitionState& PartitionState : Partitions)
	{
		PartitionBytes += PartitionState.AvailChunkBits.GetAllocatedSize();
	}
	return Array.GetAllocatedSize() + ValidItems.GetAllocatedSize() + ChunkPartitions.GetAllocatedSize() + ChunkInfos.GetAllocatedSize()
		+ PartitionBytes + FreeChunkBits.GetAllocatedSize();
}

template<typename T>
bool TPartitionedSparseArray<T>::IsValidIndex(const int32 Index) const
{
	return ValidItems.IsSet(Index);
}

template<typename T>
const FChunkedBitArray& TPartitionedSparseArray<T>::GetValidItems() const
{
	return ValidItems;
}

template<typename T>
int32 TPartitionedSparseArray<T>::GetPartition(const uint32 Index) const
{
	return ChunkPartitions.GetOr(Index >> ChunkShift, INDEX_NONE);
}

template<typename T>
int32 TPartitionedSparseArray<T>::NumChunks() const
{
	return static_cast<int32>(ChunkPartitions.Num());
}

template<typename T>
int32 TPartitionedSparseArray<T>::GetChunkPartition(const int32 ChunkIndex) const
{
	return ChunkPartitions.GetOr(static_cast<uint32>(ChunkIndex), INDEX_NONE);
}

template<typename T>
TPartitionedSparseArray<T>::TPartitionedSparseArray()
{
	static_assert(sizeof(FElementStorageSlot) == sizeof(T), "Element slots add no padding to T");
}

template<typename T>
TPartitionedSparseArray<T>::~TPartitionedSparseArray()
{
	// The backing array holds raw slots: only the live elements are constructed.
	if constexpr (!std::is_trivially_destructible_v<T>)
	{
		ValidItems.ForEachSetWord([this](const int32 WordIndex, uint64 Bits)
		{
			for (; Bits; Bits &= Bits - 1)
			{
				(*this)[(static_cast<uint32>(WordIndex) << ChunkShift) + static_cast<uint32>(FMath::CountTrailingZeros64(Bits))].~T();
			}
		});
	}
	NumItems.store(0, std::memory_order_relaxed);
}

template<typename T>
typename TPartitionedSparseArray<T>::FPartitionState& TPartitionedSparseArray<T>::GetPartitionState(const int32 PartitionId)
{
	check(PartitionId >= 0);
	if (Partitions.Num() <= PartitionId)
	{
		Partitions.SetNum(PartitionId + 1);
	}
	return Partitions[PartitionId];
}

template<typename T>
int32 TPartitionedSparseArray<T>::FindAvailChunk(const int32 PartitionId)
{
	FPartitionState& PartitionState = GetPartitionState(PartitionId);
	if (PartitionState.LowestAvailChunk != INDEX_NONE)
	{
		return PartitionState.LowestAvailChunk;
	}
	for (; PartitionState.FirstAvailWord < PartitionState.AvailChunkBits.Num(); ++PartitionState.FirstAvailWord)
	{
		if (const uint64 AvailWord = PartitionState.AvailChunkBits[PartitionState.FirstAvailWord])
		{
			PartitionState.LowestAvailChunk = (PartitionState.FirstAvailWord << WordShift) + static_cast<int32>(FMath::CountTrailingZeros64(AvailWord));
			return PartitionState.LowestAvailChunk;
		}
	}
	return INDEX_NONE;
}

template<typename T>
void TPartitionedSparseArray<T>::LinkAvail(const int32 PartitionId, const int32 ChunkIndex)
{
	FPartitionState& PartitionState = Partitions[PartitionId];
	const int32 AvailWordIndex = ChunkIndex >> WordShift;
	if (AvailWordIndex >= PartitionState.AvailChunkBits.Num())
	{
		PartitionState.AvailChunkBits.SetNumZeroed(AvailWordIndex + 1);
	}
	PartitionState.AvailChunkBits[AvailWordIndex] |= 1ull << (ChunkIndex & (WordBits - 1));
	PartitionState.FirstAvailWord = FMath::Min(PartitionState.FirstAvailWord, AvailWordIndex);
	if (PartitionState.LowestAvailChunk != INDEX_NONE && ChunkIndex < PartitionState.LowestAvailChunk)
	{
		PartitionState.LowestAvailChunk = ChunkIndex;
	}
}

template<typename T>
void TPartitionedSparseArray<T>::UnlinkAvail(const int32 PartitionId, const int32 ChunkIndex)
{
	// FindAvailChunk moves FirstAvailWord past the words this empties, and finds the next lowest chunk
	FPartitionState& PartitionState = Partitions[PartitionId];
	PartitionState.AvailChunkBits[ChunkIndex >> WordShift] &= ~(1ull << (ChunkIndex & (WordBits - 1)));
	if (PartitionState.LowestAvailChunk == ChunkIndex)
	{
		PartitionState.LowestAvailChunk = INDEX_NONE;
	}
}

template<typename T>
int32 TPartitionedSparseArray<T>::AcquireChunkForPartition(const int32 PartitionId)
{
	int32 ChunkIndex = INDEX_NONE;
	for (; FirstFreeWord < FreeChunkBits.Num(); ++FirstFreeWord)
	{
		if (uint64& FreeWord = FreeChunkBits[FirstFreeWord])
		{
			// Recycle the lowest empty chunk of the global pool, fresh again
			ChunkIndex = (FirstFreeWord << WordShift) + static_cast<int32>(FMath::CountTrailingZeros64(FreeWord));
			FreeWord &= FreeWord - 1;
			break;
		}
	}
	if (ChunkIndex == INDEX_NONE)
	{
		// Carve a fresh chunk off the tail
		ChunkIndex = static_cast<int32>(ChunkPartitions.Num());
		Array.GrowToNum((static_cast<uint32>(ChunkIndex) + 1) << ChunkShift);
		ChunkInfos.AddDefaulted();
		// Constructed before Size is published: GetChunkPartition reads it lock-free
		ChunkPartitions.GrowToNumConstructed(static_cast<uint32>(ChunkIndex) + 1, INDEX_NONE);
	}
	// Bind BEFORE any id from this chunk is published - lock-free GetPartition readers that hold a
	// valid id are then guaranteed to see the binding.
	ChunkPartitions[static_cast<uint32>(ChunkIndex)] = PartitionId;
	LinkAvail(PartitionId, ChunkIndex);
	return ChunkIndex;
}

template<typename T>
void* TPartitionedSparseArray<T>::AddUninitialized(uint32& OutIndex, const int32 PartitionId)
{
	UE::TUniqueLock Lock(FreeListLock);
	const uint32 Index = AllocateIndexLocked(PartitionId);
	ValidItems.PadToNum(Index + 1);
	ValidItems.SetWordBitSingleWriter(Index);
	NumItems.fetch_add(1);

	OutIndex = Index;
	return Array[Index].SlotBytes;
}

template<typename T>
void TPartitionedSparseArray<T>::AddUninitializedBatch(const int32 NumSlots, const int32 PartitionId, TArray<uint32>& OutIndices)
{
	UE::TUniqueLock Lock(FreeListLock);
	OutIndices.Reserve(OutIndices.Num() + NumSlots);
	FChunkedBitArray::FBatchedBitSetter ValidBits(ValidItems);
	for (int32 SlotIndex = 0; SlotIndex < NumSlots;)
	{
		// The ids of a chunk never used yet go in one run, the chunk's freed slots one by one
		uint32 FirstIndex;
		int32 NumRunSlots = 1;
		const int32 AvailChunkIndex = FindAvailChunk(PartitionId);
		FChunkInfo* const Info = AvailChunkIndex != INDEX_NONE ? &ChunkInfos[static_cast<uint32>(AvailChunkIndex)] : nullptr;
		if (Info && Info->FreedMask == 0)
		{
			NumRunSlots = FMath::Min(static_cast<int32>(ChunkSize) - static_cast<int32>(Info->FreshUsed), NumSlots - SlotIndex);
			FirstIndex = (static_cast<uint32>(AvailChunkIndex) << ChunkShift) + Info->FreshUsed;
			Info->FreshUsed += static_cast<uint16>(NumRunSlots);
			Info->LiveCount += static_cast<uint16>(NumRunSlots);
			if (Info->FreshUsed == ChunkSize)
			{
				UnlinkAvail(PartitionId, AvailChunkIndex); // chunk exhausted
			}
		}
		else
		{
			FirstIndex = AllocateIndexLocked(PartitionId);
		}
		const uint32 LastIndex = FirstIndex + NumRunSlots - 1;
		if (!ValidItems.IsValidIndex(static_cast<int32>(LastIndex)))
		{
			ValidBits.FlushPendingBits();
			ValidItems.PadToNum(LastIndex + 1);
		}
		for (uint32 Index = FirstIndex; Index <= LastIndex; ++Index)
		{
			ValidBits.SetWordBit(static_cast<int32>(Index));
			OutIndices.Add(Index);
		}
		SlotIndex += NumRunSlots;
	}
	ValidBits.FlushPendingBits();
	NumItems.fetch_add(NumSlots);
}

template<typename T>
uint32 TPartitionedSparseArray<T>::AllocateIndexLocked(const int32 PartitionId)
{
	int32 ChunkIndex = FindAvailChunk(PartitionId);
	if (ChunkIndex == INDEX_NONE)
	{
		ChunkIndex = AcquireChunkForPartition(PartitionId);
	}

	FChunkInfo& Info = ChunkInfos[static_cast<uint32>(ChunkIndex)];
	uint32 LocalIndex;
	if (Info.FreedMask != 0)
	{
		// The lowest freed slot: below the fresh ones, so the lowest free id of the chunk
		LocalIndex = static_cast<uint32>(FMath::CountTrailingZeros64(Info.FreedMask));
		Info.FreedMask &= Info.FreedMask - 1;
	}
	else
	{
		LocalIndex = Info.FreshUsed++;
	}
	++Info.LiveCount;
	if (Info.FreedMask == 0 && Info.FreshUsed == ChunkSize)
	{
		UnlinkAvail(PartitionId, ChunkIndex); // chunk exhausted
	}

	return (static_cast<uint32>(ChunkIndex) << ChunkShift) + LocalIndex;
}

template<typename T>
uint32 TPartitionedSparseArray<T>::Add(const T& Value, const int32 PartitionId)
{
	uint32 Index;
	new (AddUninitialized(Index, PartitionId)) T(Value);
	return Index;
}

template<typename T>
template <typename... ArgsType>
uint32 TPartitionedSparseArray<T>::Emplace(const int32 PartitionId, ArgsType&&... Args)
{
	uint32 OutIndex;
	new (AddUninitialized(OutIndex, PartitionId)) T(Forward<ArgsType>(Args)...);
	return OutIndex;
}

template<typename T>
void TPartitionedSparseArray<T>::RemoveAt(uint32 Index)
{
	(*this)[Index].~T();

	UE::TUniqueLock Lock(FreeListLock);
	FreeChunkIds(Index >> ChunkShift, 1ull << (Index & (ChunkSize - 1)));
	NumItems.fetch_sub(1);
}

template<typename T>
template<typename IndexFunctionType>
void TPartitionedSparseArray<T>::RemoveAtBatch(const int32 NumIndices, const IndexFunctionType& GetIndex)
{
	UE::TUniqueLock Lock(FreeListLock);
	int32 NumRemoved = 0;
	uint32 Index = NumIndices > 0 ? GetIndex(0) : 0;
	for (int32 BatchIndex = 0; BatchIndex < NumIndices;)
	{
		// The ids of one chunk in a row go together, in a register: a chunk they empty is released whole
		const uint32 ChunkIndex = Index >> ChunkShift;
		uint64 ChunkBits = 0;
		do
		{
			ChunkBits |= 1ull << (Index & (ChunkSize - 1));
			Index = ++BatchIndex < NumIndices ? GetIndex(BatchIndex) : 0;
		}
		while (BatchIndex < NumIndices && (Index >> ChunkShift) == ChunkIndex);

		ChunkBits &= ValidItems.GetWordBits(static_cast<int32>(ChunkIndex));
		if constexpr (!std::is_trivially_destructible_v<T>)
		{
			for (uint64 Bits = ChunkBits; Bits; Bits &= Bits - 1)
			{
				(*this)[(ChunkIndex << ChunkShift) + static_cast<uint32>(FMath::CountTrailingZeros64(Bits))].~T();
			}
		}
		if (ChunkBits != 0)
		{
			FreeChunkIds(ChunkIndex, ChunkBits);
			NumRemoved += static_cast<int32>(FMath::CountBits64(ChunkBits));
		}
	}
	NumItems.fetch_sub(NumRemoved);
}

template<typename T>
void TPartitionedSparseArray<T>::FreeChunkIds(const uint32 ChunkIndex, const uint64 ChunkBits)
{
	FChunkInfo& Info = ChunkInfos[ChunkIndex];
	const int32 PartitionId = ChunkPartitions[ChunkIndex];
	const bool bWasExhausted = (Info.FreedMask == 0 && Info.FreshUsed == ChunkSize);
	ValidItems.ClearWordBitsSingleWriter(static_cast<int32>(ChunkIndex), ChunkBits);
	Info.LiveCount -= static_cast<uint16>(FMath::CountBits64(ChunkBits));

	if (Info.LiveCount == 0)
	{
		// Fully empty: release the chunk to the global pool for re-binding (possibly to another
		// partition), as fresh: its ids come again in order, in one run
		if (!bWasExhausted)
		{
			UnlinkAvail(PartitionId, static_cast<int32>(ChunkIndex));
		}
		Info.FreedMask = 0;
		Info.FreshUsed = 0;
		ChunkPartitions[ChunkIndex] = INDEX_NONE;
		const int32 FreeWordIndex = static_cast<int32>(ChunkIndex >> WordShift);
		if (FreeWordIndex >= FreeChunkBits.Num())
		{
			FreeChunkBits.SetNumZeroed(FreeWordIndex + 1);
		}
		FreeChunkBits[FreeWordIndex] |= 1ull << (ChunkIndex & (WordBits - 1));
		FirstFreeWord = FMath::Min(FirstFreeWord, FreeWordIndex);
		return;
	}
	Info.FreedMask |= ChunkBits;
	if (bWasExhausted)
	{
		// First free slots in a previously exhausted chunk: it becomes available again
		LinkAvail(PartitionId, static_cast<int32>(ChunkIndex));
	}
}

}
