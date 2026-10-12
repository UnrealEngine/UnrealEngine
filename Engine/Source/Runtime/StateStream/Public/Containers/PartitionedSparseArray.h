// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Pow2ChunkedArray.h"
#include "ChunkedBitArray.h"

#include <atomic>

namespace UE::StateStream::Private
{

/** TStableSparseArray whose ids come in chunks of 64, each bound to one partition (e.g. an entity source
 *  type) when acquired. GetPartition is then a lock-free read of per-chunk data written before any of its ids
 *  is published, and a partition's ids fill whole FChunkedBitArray words. Emptied chunks return to a global
 *  pool and can be bound to another partition. */
template<typename T>
class TPartitionedSparseArray
{
public:
	enum : uint32 { ChunkSize = 64 };
	enum : uint32 { ChunkShift = 6 };

	inline TPartitionedSparseArray();
	inline ~TPartitionedSparseArray();

	/** Allocate a slot from the given partition (0 = default partition) */
	inline uint32 Add(const T& Value, const int32 PartitionId = 0);
	inline void* AddUninitialized(uint32& OutIndex, const int32 PartitionId = 0);

	template <typename... ArgsType>
	inline uint32 Emplace(const int32 PartitionId, ArgsType&&... Args);

	inline void RemoveAt(uint32 Index);

	inline T& operator[](uint32 Index) { return Array[Index]; }
	inline const T& operator[](uint32 Index) const { return Array[Index]; }

	inline uint32 GetUsedCount() const
	{
		return static_cast<uint32>(NumItems.load());
	}
	inline int32 Num() const { return Array.Num(); }
	inline bool IsValidIndex(const int32 Index) const { return ValidItems.IsSet(Index); }
	inline const FChunkedBitArray& GetValidItems() const { return ValidItems; }

	/** Partition the id was minted from (lock-free; INDEX_NONE for an unbound/out-of-range chunk) */
	inline int32 GetPartition(const uint32 Index) const
	{
		return ChunkPartitions.GetOr(Index >> ChunkShift, INDEX_NONE);
	}

	/** Chunk-level access for per-partition mask building (chunk c covers ids [c*64, c*64+64)) */
	inline int32 NumChunks() const { return static_cast<int32>(ChunkPartitions.Num()); }
	inline int32 GetChunkPartition(const int32 ChunkIndex) const
	{
		return ChunkPartitions.GetOr(static_cast<uint32>(ChunkIndex), INDEX_NONE);
	}

private:
	static constexpr uint32 InvalidLocal = ~0u;

	/** Per-chunk allocation state - only mutated under FreeListLock */
	struct FChunkInfo
	{
		/** Head of the intrusive freed-slot list (LOCAL index within the chunk; links stored in the
		 *  freed elements' memory, TStableSparseArray-style) */
		uint32 FirstFreeLocal = InvalidLocal;
		/** Doubly-linked membership in the owning partition's available-chunk list (or the global
		 *  free-chunk pool, singly via NextAvail) */
		int32 NextAvail = INDEX_NONE;
		int32 PrevAvail = INDEX_NONE;
		/** Bump-allocation watermark: slots [FreshUsed, ChunkSize) have never been constructed */
		uint8 FreshUsed = 0;
		/** Live (constructed, valid) slots in this chunk */
		uint8 LiveCount = 0;
	};

	/** Per-partition allocation state - only accessed under FreeListLock */
	struct FPartitionState
	{
		/** Head of this partition's available-chunk list (chunks with a free slot or fresh space) */
		int32 FirstAvailChunk = INDEX_NONE;
	};

	inline FPartitionState& GetPartitionState(const int32 PartitionId);
	inline int32 AcquireChunkForPartition(const int32 PartitionId);
	inline void LinkAvail(const int32 PartitionId, const int32 ChunkIndex);
	inline void UnlinkAvail(const int32 PartitionId, const int32 ChunkIndex);

	/** Serializes all allocation/free bookkeeping (chunk binding, avail lists, counters). Readers of
	 *  published data never take it. Mutable so const readers could snapshot coherently if ever needed. */
	mutable UE::FMutex FreeListLock;

	/** Element slots. Grown in whole chunks under the lock (GrowToNum); slots are uninitialized until
	 *  first allocation - the destructor reconstructs non-live slots so uniform destruction is safe. */
	FPow2ChunkedArray<T> Array;

	/** One bit per id: currently allocated. Lock-free readable (pointer-stable). */
	FChunkedBitArray ValidItems;

	/** Chunk -> partition id (INDEX_NONE = unbound). Written under the lock BEFORE any id of the chunk
	 *  is published, read lock-free by GetPartition. */
	FPow2ChunkedArray<int32> ChunkPartitions;

	/** Chunk allocation state, parallel to ChunkPartitions */
	FPow2ChunkedArray<FChunkInfo> ChunkInfos;

	/** Partition states, indexed by partition id (dense small ids) */
	TArray<FPartitionState> Partitions;

	/** Global pool of fully-empty chunks awaiting re-binding (chained via FChunkInfo::NextAvail) */
	int32 FirstFreeChunk = INDEX_NONE;

	std::atomic<int32> NumItems = 0;
};

template<typename T>
TPartitionedSparseArray<T>::TPartitionedSparseArray()
{
	static_assert(sizeof(T) >= sizeof(uint32), "Freed slots store an intrusive link in the element memory");
}

template<typename T>
TPartitionedSparseArray<T>::~TPartitionedSparseArray()
{
	// Bring every non-live slot back to a destructible state so the backing array's uniform
	// destruction is valid: fresh (never-constructed) slots get constructed; freed slots (destructed,
	// holding the intrusive link) get reconstructed - the TStableSparseArray destructor pattern.
	if (!std::is_trivially_destructible_v<T>)
	{
		for (uint32 ChunkIndex = 0, ChunkCount = ChunkInfos.Num(); ChunkIndex < ChunkCount; ++ChunkIndex)
		{
			FChunkInfo& Info = ChunkInfos[ChunkIndex];
			for (uint32 Local = Info.FreshUsed; Local < ChunkSize; ++Local)
			{
				new (&Array[(ChunkIndex << ChunkShift) + Local]) T();
			}
			uint32 Local = Info.FirstFreeLocal;
			while (Local != InvalidLocal)
			{
				T& Element = Array[(ChunkIndex << ChunkShift) + Local];
				Local = *reinterpret_cast<uint32*>(&Element);
				new (&Element) T();
			}
		}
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
void TPartitionedSparseArray<T>::LinkAvail(const int32 PartitionId, const int32 ChunkIndex)
{
	FPartitionState& PartitionState = Partitions[PartitionId];
	FChunkInfo& Info = ChunkInfos[static_cast<uint32>(ChunkIndex)];
	Info.PrevAvail = INDEX_NONE;
	Info.NextAvail = PartitionState.FirstAvailChunk;
	if (PartitionState.FirstAvailChunk != INDEX_NONE)
	{
		ChunkInfos[static_cast<uint32>(PartitionState.FirstAvailChunk)].PrevAvail = ChunkIndex;
	}
	PartitionState.FirstAvailChunk = ChunkIndex;
}

template<typename T>
void TPartitionedSparseArray<T>::UnlinkAvail(const int32 PartitionId, const int32 ChunkIndex)
{
	FPartitionState& PartitionState = Partitions[PartitionId];
	FChunkInfo& Info = ChunkInfos[static_cast<uint32>(ChunkIndex)];
	if (Info.PrevAvail != INDEX_NONE)
	{
		ChunkInfos[static_cast<uint32>(Info.PrevAvail)].NextAvail = Info.NextAvail;
	}
	else
	{
		PartitionState.FirstAvailChunk = Info.NextAvail;
	}
	if (Info.NextAvail != INDEX_NONE)
	{
		ChunkInfos[static_cast<uint32>(Info.NextAvail)].PrevAvail = Info.PrevAvail;
	}
	Info.NextAvail = INDEX_NONE;
	Info.PrevAvail = INDEX_NONE;
}

template<typename T>
int32 TPartitionedSparseArray<T>::AcquireChunkForPartition(const int32 PartitionId)
{
	int32 ChunkIndex = FirstFreeChunk;
	if (ChunkIndex != INDEX_NONE)
	{
		// Recycle an empty chunk from the global pool (its free list / watermark survive re-binding)
		FirstFreeChunk = ChunkInfos[static_cast<uint32>(ChunkIndex)].NextAvail;
		ChunkInfos[static_cast<uint32>(ChunkIndex)].NextAvail = INDEX_NONE;
	}
	else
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

	FPartitionState& PartitionState = GetPartitionState(PartitionId);
	int32 ChunkIndex = PartitionState.FirstAvailChunk;
	if (ChunkIndex == INDEX_NONE)
	{
		ChunkIndex = AcquireChunkForPartition(PartitionId);
	}

	FChunkInfo& Info = ChunkInfos[static_cast<uint32>(ChunkIndex)];
	uint32 LocalIndex;
	if (Info.FirstFreeLocal != InvalidLocal)
	{
		LocalIndex = Info.FirstFreeLocal;
		Info.FirstFreeLocal = *reinterpret_cast<uint32*>(&Array[(static_cast<uint32>(ChunkIndex) << ChunkShift) + LocalIndex]);
	}
	else
	{
		LocalIndex = Info.FreshUsed++;
	}
	++Info.LiveCount;
	if (Info.FirstFreeLocal == InvalidLocal && Info.FreshUsed == ChunkSize)
	{
		UnlinkAvail(PartitionId, ChunkIndex); // chunk exhausted
	}

	const uint32 Index = (static_cast<uint32>(ChunkIndex) << ChunkShift) + LocalIndex;
	ValidItems.PadToNum(Index + 1);
	ValidItems.SetBit(Index);
	NumItems.fetch_add(1);

	OutIndex = Index;
	return &Array[Index];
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
	T& Element = Array[Index];
	Element.~T();

	UE::TUniqueLock Lock(FreeListLock);

	const int32 ChunkIndex = static_cast<int32>(Index >> ChunkShift);
	FChunkInfo& Info = ChunkInfos[static_cast<uint32>(ChunkIndex)];
	const int32 PartitionId = ChunkPartitions[static_cast<uint32>(ChunkIndex)];
	const bool bWasExhausted = (Info.FirstFreeLocal == InvalidLocal && Info.FreshUsed == ChunkSize);

	*reinterpret_cast<uint32*>(&Element) = Info.FirstFreeLocal;
	Info.FirstFreeLocal = Index & (ChunkSize - 1);
	--Info.LiveCount;
	ValidItems.ClearBit(Index);
	NumItems.fetch_sub(1);

	if (Info.LiveCount == 0)
	{
		// Fully empty: release the chunk to the global pool for re-binding (possibly to another
		// partition). Its internal free list / watermark stay intact and are reused on re-acquisition.
		if (!bWasExhausted)
		{
			UnlinkAvail(PartitionId, ChunkIndex);
		}
		ChunkPartitions[static_cast<uint32>(ChunkIndex)] = INDEX_NONE;
		Info.NextAvail = FirstFreeChunk;
		Info.PrevAvail = INDEX_NONE;
		FirstFreeChunk = ChunkIndex;
	}
	else if (bWasExhausted)
	{
		// First free slot in a previously exhausted chunk: it becomes available again
		LinkAvail(PartitionId, ChunkIndex);
	}
}

}
