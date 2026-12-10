// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// HEADER_UNIT_SKIP - Not included directly

#if PLATFORM_HAS_FPlatformVirtualMemoryBlock
/*
 *  Perform checks that ensure that the pools are working as intended. This is not necessary in builds that are used for Shipping/Test or for the Development editor.
 */
#define UE4_TMEMORY_POOL_DO_SANITY_CHECKS		(UE_BUILD_DEBUG || (UE_BUILD_DEVELOPMENT && !UE_EDITOR))

#include <atomic>

/** Bytes of freed pool blocks that all TMemoryPools keep committed instead of decommitting them (see -vmapoolcachemb=) */
extern CORE_API std::atomic<int64> GMemoryPoolResidentFreeBytes;
/**
 * Upper limit for GMemoryPoolResidentFreeBytes. 0 or less decommits every freed block at once, as before.
 * Pools that are kept only for their resident blocks also keep their committed headers, which the limit does not count.
 */
extern CORE_API int64 GMemoryPoolResidentFreeLimit;
/** Keeps every freed pool block committed, regardless of GMemoryPoolResidentFreeLimit, until FMallocBinned2::OnPreFork clears it (see -novmapoolevictprefork) */
extern CORE_API bool GMemoryPoolKeepAllFreeBlocksUntilFork;

/**
* Class for managing allocations of the size no larger than BlockSize.
*
* @param CommitAddressRange function to let the OS know that a range needs to be backed by physical RAM
* @param EvictAddressRange function to let the OS know that the RAM pages backing an address range can be evicted.
* @param RequiredAlignment alignment for the addresses returned from this pool
*/
template<
	SIZE_T RequiredAlignment
>
class TMemoryPool
{
protected:

	/** Size of a single block */
	SIZE_T		BlockSize;

	/** Beginning of the pool (an address in memory), cast to SIZE_T for arithmetic ops. */
	SIZE_T		AlignedPoolStart;

	/** End of the pool (an address in memory), cast to SIZE_T for arithmetic ops. */
	SIZE_T		AlignedPoolEnd;

	/** Num of the blocks to cache */
	SIZE_T		NumBlocks;

	/** A bit mask of the free blocks: 0 used, 1 free - because that way it's easier to scan */
	uint8*		Bitmask;

	/** Size of the bitmask in bytes */
	SIZE_T		BitmaskSizeInBytes;

	/** Current length of the stack. */
	SIZE_T		NumFreeBlocks;

	/** When we're allocating less than block size, only BlockSize - Size is going to be used. */
	SIZE_T 		UsefulMemorySize;

	FPlatformMemory::FPlatformVirtualMemoryBlock VMBlock;

	/** A freed block that stays committed, so that the next Allocate() reuses it without a page fault */
	struct FResidentFreeBlock
	{
		uint32 BlockIndex;
		/** How much of the block, from its start, can still be committed */
		uint32 CommittedSize;
	};

	/**
	 * The resident free blocks. They stay marked as used in Bitmask but count in NumFreeBlocks, so NumFreeBlocks can exceed
	 * the free bits in Bitmask.
	 */
	static constexpr int32 MaxResidentFreeBlocks = 32;
	FResidentFreeBlock ResidentFreeBlocks[MaxResidentFreeBlocks];
	int32		NumResidentFreeBlocks;

#if UE4_TMEMORY_POOL_DO_SANITY_CHECKS
	FThreadSafeCounter NoConcurrentAccess; // Tests that this is not being accessed on multiple threads at once, see TestPAL mallocthreadtest
#endif // UE4_TMEMORY_POOL_DO_SANITY_CHECKS

public:

	TMemoryPool(SIZE_T InBlockSize, SIZE_T InAlignedPoolStart, SIZE_T InNumBlocks, uint8* InBitmask, FPlatformMemory::FPlatformVirtualMemoryBlock& InVMBlock)
		: BlockSize(InBlockSize)
		, AlignedPoolStart(InAlignedPoolStart)
		, AlignedPoolEnd(InAlignedPoolStart + InBlockSize * (SIZE_T)InNumBlocks)
		, NumBlocks(InNumBlocks)
		, Bitmask(InBitmask)
		, BitmaskSizeInBytes(BitmaskMemorySize(NumBlocks))
		, NumFreeBlocks(InNumBlocks)
		, UsefulMemorySize(0)
		, VMBlock(InVMBlock)
		, NumResidentFreeBlocks(0)
	{
#if UE4_TMEMORY_POOL_DO_SANITY_CHECKS
		checkf((AlignedPoolStart % RequiredAlignment) == 0, TEXT("Non-aligned pool address passed to a TMemoryPool"));
#endif // UE4_TMEMORY_POOL_DO_SANITY_CHECKS

		FMemory::Memset(Bitmask, 0xFF, BitmaskSizeInBytes);
		//checkf(NumFreeBlocks == CalculateFreeBlocksInBitmap(), TEXT("Mismatch between a bitmap and NumFreeBlocks at the very beginning"));

		// decommit all the memory
		VMBlock.DecommitByPtr(reinterpret_cast<void *>(AlignedPoolStart), Align(NumBlocks * BlockSize, FPlatformMemory::FPlatformVirtualMemoryBlock::GetCommitAlignment()));
	}

	~TMemoryPool()
	{
		GMemoryPoolResidentFreeBytes.fetch_sub(static_cast<int64>(NumResidentFreeBlocks * BlockSize), std::memory_order_relaxed);
	}

	/** We always allocate in BlockSize chunks, Size is only passed for more accurate Commit() */
	void* Allocate(SIZE_T Size)
	{
#if UE4_TMEMORY_POOL_DO_SANITY_CHECKS
		checkf(Size <= BlockSize, TEXT("Attempting to allocate %llu bytes from a memory pool of %llu byte blocks"), (uint64)Size, (uint64)BlockSize);

		checkf(NoConcurrentAccess.Increment() == 1, TEXT("TMemoryPool is being accessed on multiple threads. The class is not thread safe, add locking!."));
#endif // UE4_TMEMORY_POOL_DO_SANITY_CHECKS

		void* Address = nullptr;
		if (LIKELY(NumFreeBlocks > 0))
		{
			//checkf(NumFreeBlocks == CalculateFreeBlocksInBitmap(), TEXT("Mismatch between a bitmap and NumFreeBlocks before Allocate()ing"));
			const SIZE_T UsedSize = Align(Size, FPlatformMemory::FPlatformVirtualMemoryBlock::GetCommitAlignment());
			const bool bReusesResidentBlock = NumResidentFreeBlocks > 0;
			Address = bReusesResidentBlock ? TakeResidentFreeBlock(UsedSize) : FindFirstFreeAndMarkUsed();
			--NumFreeBlocks;
			UsefulMemorySize += Size;
			//checkf(NumFreeBlocks == CalculateFreeBlocksInBitmap(), TEXT("Mismatch between a bitmap and NumFreeBlocks after Allocate()ing"));

#if UE4_TMEMORY_POOL_DO_SANITY_CHECKS
			checkf(Address != nullptr, TEXT("NumFreeBlocks and bitmask of the free blocks are not in sync - bug in TMemoryPool"));
#endif // UE4_TMEMORY_POOL_DO_SANITY_CHECKS

			// make sure this address range is backed by the actual RAM (TakeResidentFreeBlock() commits what a resident block lacks)
			if (!bReusesResidentBlock)
			{
				VMBlock.CommitByPtr(Address, UsedSize);
			}

		}

#if UE4_TMEMORY_POOL_DO_SANITY_CHECKS
		checkf(NoConcurrentAccess.Decrement() == 0, TEXT("TMemoryPool is being accessed on multiple threads. The class is not thread safe, add locking!."));
#endif // UE4_TMEMORY_POOL_DO_SANITY_CHECKS

		return Address;
	}

	/** We always free BlockSize-d chunks. */
	void Free(void *Ptr, SIZE_T Size)
	{
		// first, check if the block is ours at all. This may happen if allocations spilled over to regular BAFO() when the pool is full, but it is unlikely.
#if UE4_TMEMORY_POOL_DO_SANITY_CHECKS
		checkf(WasAllocatedFromThisPool(Ptr, BlockSize), TEXT("Address passed to Free() of a pool of block size %llu was not allocated in it (address: %p, boundaries: %p - %p"),
			(uint64)BlockSize,
			Ptr,
			reinterpret_cast<void *>(AlignedPoolStart),
			reinterpret_cast<void *>(AlignedPoolEnd)
			);

		checkf((reinterpret_cast<SIZE_T>(Ptr) % RequiredAlignment == 0), TEXT("Address passed to Free() of a pool of block size %llu was not aligned to %llu bytes (address: %p)"),
			(uint64)BlockSize,
			(uint64)RequiredAlignment,
			Ptr
			);

		checkf(NoConcurrentAccess.Increment() == 1, TEXT("TMemoryPool is being accessed on multiple threads. The class is not thread safe, add locking!."));
#endif // UE4_TMEMORY_POOL_DO_SANITY_CHECKS

		// add the pointer back to the pool
		//checkf(NumFreeBlocks == CalculateFreeBlocksInBitmap(), TEXT("Mismatch between a bitmap and NumFreeBlocks before Free()ing"));
#if UE4_TMEMORY_POOL_DO_SANITY_CHECKS
		// TryKeepResident() skips MarkFree() and its double-free check, so check both kinds of free block here:
		// a resident block is still marked as used in Bitmask, a decommitted one is marked as free.
		for (int32 Index = 0; Index < NumResidentFreeBlocks; ++Index)
		{
			checkf(GetResidentFreeBlock(Index) != Ptr, TEXT("Free() - double freeing the pointer %p"), Ptr);
		}
		{
			const SIZE_T BitIndex = (reinterpret_cast<SIZE_T>(Ptr) - AlignedPoolStart) / BlockSize;
			checkf(!IsMarkedFree(BitIndex), TEXT("Free() - double freeing the pointer %p"), Ptr);
		}
#endif // UE4_TMEMORY_POOL_DO_SANITY_CHECKS
		NumFreeBlocks++;
		UsefulMemorySize -= Size;
		if (!TryKeepResident(Ptr, Size))
		{
			MarkFree(Ptr);

			// evict this memory
			VMBlock.DecommitByPtr(Ptr, BlockSize);
		}
		//checkf(NumFreeBlocks == CalculateFreeBlocksInBitmap(), TEXT("Mismatch between a bitmap and NumFreeBlocks after Free()ing"));

#if UE4_TMEMORY_POOL_DO_SANITY_CHECKS
		// check that we never free more than we allocated
		checkf(NumFreeBlocks <= NumBlocks, TEXT("Too many frees!"));

		checkf(NoConcurrentAccess.Decrement() == 0, TEXT("TMemoryPool is being accessed on multiple threads. The class is not thread safe, add locking!."));
#endif // UE4_TMEMORY_POOL_DO_SANITY_CHECKS
	}

	bool HasResidentFreeBlocks() const
	{
		return NumResidentFreeBlocks > 0;
	}

	int32 GetNumResidentFreeBlocks() const
	{
		return NumResidentFreeBlocks;
	}

	void* GetResidentFreeBlock(int32 Index) const
	{
		return reinterpret_cast<void*>(AlignedPoolStart + ResidentFreeBlocks[Index].BlockIndex * BlockSize);
	}

	/** Decommits the resident free blocks, for example before a fork, so that a child process never reuses pages that it shares with the parent. */
	void DecommitResidentFreeBlocks()
	{
		// Sort by address (insertion sort, at most MaxResidentFreeBlocks entries), so that adjacent blocks are decommitted in one call
		for (int32 Index = 1; Index < NumResidentFreeBlocks; ++Index)
		{
			const FResidentFreeBlock Block = ResidentFreeBlocks[Index];
			int32 InsertIndex = Index;
			for (; InsertIndex > 0 && ResidentFreeBlocks[InsertIndex - 1].BlockIndex > Block.BlockIndex; --InsertIndex)
			{
				ResidentFreeBlocks[InsertIndex] = ResidentFreeBlocks[InsertIndex - 1];
			}
			ResidentFreeBlocks[InsertIndex] = Block;
		}

		int32 RangeStart = 0;
		for (int32 Index = 0; Index < NumResidentFreeBlocks; ++Index)
		{
			MarkFree(GetResidentFreeBlock(Index));
			const bool bRangeEnds = Index + 1 == NumResidentFreeBlocks || ResidentFreeBlocks[Index + 1].BlockIndex != ResidentFreeBlocks[Index].BlockIndex + 1;
			if (bRangeEnds)
			{
				VMBlock.DecommitByPtr(GetResidentFreeBlock(RangeStart), static_cast<SIZE_T>(Index + 1 - RangeStart) * BlockSize);
				RangeStart = Index + 1;
			}
		}
		GMemoryPoolResidentFreeBytes.fetch_sub(static_cast<int64>(NumResidentFreeBlocks * BlockSize), std::memory_order_relaxed);
		NumResidentFreeBlocks = 0;
	}

	static SIZE_T BitmaskMemorySize(SIZE_T NumBlocks)
	{
		return (NumBlocks / 8) + ((NumBlocks & 7) ? 1 : 0); 
	}

private:

	/** Whether Bitmask marks the block as free. A resident free block is still marked as used. */
	bool IsMarkedFree(SIZE_T BlockIndex) const
	{
		return (Bitmask[BlockIndex / 8] & (1 << (BlockIndex & 7))) != 0;
	}

	void MarkFree(void *Ptr)
	{
		// calculate the bit number
		SIZE_T PtrOffset = reinterpret_cast<SIZE_T>(Ptr);
		SIZE_T BitIndex = (PtrOffset - AlignedPoolStart) / BlockSize;

#if UE4_TMEMORY_POOL_DO_SANITY_CHECKS
		checkf(BitIndex < NumBlocks, TEXT("Incorrect pointer %p passed to MarkFree()"), Ptr);
#endif // UE4_TMEMORY_POOL_DO_SANITY_CHECKS

		SIZE_T ByteIndex = BitIndex / 8;
		uint8 Byte = Bitmask[ByteIndex];

		int32 IndexInByte = static_cast<int32>(BitIndex & 0x7);
#if UE4_TMEMORY_POOL_DO_SANITY_CHECKS
		checkf((Byte & (1 << IndexInByte)) == 0, TEXT("MarkFree() - double freeing the pointer %p"), Ptr);
#endif // UE4_TMEMORY_POOL_DO_SANITY_CHECKS
		Byte |= (1 << IndexInByte);
		Bitmask[ByteIndex] = Byte;
	}

	void* FindFirstFreeAndMarkUsed()
	{
		uint8* CurPtr = Bitmask;

		SIZE_T BitmaskSizeInQWords = BitmaskSizeInBytes / 8;
		SIZE_T IdxQword = 0;
		while(IdxQword < BitmaskSizeInQWords)
		{
			uint64 Qword = *reinterpret_cast<uint64*>(CurPtr);
			if (UNLIKELY(Qword != 0))
			{
				// find the first free in it
				// the memory is assumed to be little endian, so we count trailing
				SIZE_T IndexOfFirstFreeInQword = FMath::CountTrailingZeros64(Qword);
				
				// mark as used
				Qword &= ~(1ULL << IndexOfFirstFreeInQword);
				*reinterpret_cast<uint64*>(CurPtr) = Qword;

				// return the address
				SIZE_T IndexOfFirstBlock = static_cast<SIZE_T>(CurPtr - Bitmask) * 8 + IndexOfFirstFreeInQword;
#if UE4_TMEMORY_POOL_DO_SANITY_CHECKS
				checkf(IndexOfFirstBlock < NumBlocks, TEXT("Allocating outside of pool - TMemoryPool error."));
#endif // UE4_TMEMORY_POOL_DO_SANITY_CHECKS
				return reinterpret_cast<void *>(AlignedPoolStart + IndexOfFirstBlock * BlockSize);
			}

			CurPtr += 8;
			++IdxQword;
		}

		// search byte to byte
		SIZE_T MaxIndexInLastByte = (NumBlocks & 0x7) ? (NumBlocks & 0x7) : 8;
	
		uint8* BitmaskEnd = Bitmask + BitmaskSizeInBytes;
		while(CurPtr < BitmaskEnd)
		{
			uint8 Byte = *CurPtr;
			if (UNLIKELY(Byte != 0))
			{
				// find the first free
				SIZE_T IndexOfFirstFreeInByte = FMath::CountTrailingZeros(static_cast<int32>(Byte));

				// the last byte needs a special attention
				if (LIKELY(CurPtr < BitmaskEnd - 1 || IndexOfFirstFreeInByte < MaxIndexInLastByte))
				{
					// mark as used
					Byte &= ~(1 << IndexOfFirstFreeInByte);
					*CurPtr = Byte;

					// return the address
					SIZE_T IndexOfFirstBlock = static_cast<SIZE_T>(CurPtr - Bitmask) * 8 + IndexOfFirstFreeInByte;
#if UE4_TMEMORY_POOL_DO_SANITY_CHECKS
					checkf(IndexOfFirstBlock < NumBlocks, TEXT("Allocating outside of pool - TMemoryPool error."));
#endif // UE4_TMEMORY_POOL_DO_SANITY_CHECKS
					return reinterpret_cast<void *>(AlignedPoolStart + IndexOfFirstBlock * BlockSize);
				}
			}

			++CurPtr;
		}

		return nullptr;
	}

	/** Debugging function */
	SIZE_T CalculateFreeBlocksInBitmap()
	{
		SIZE_T NumFree = 0;

		uint8* CurPtr = Bitmask;
		uint8* BitmaskEnd = Bitmask + BitmaskSizeInBytes;
		while(CurPtr < BitmaskEnd - sizeof(uint64))
		{
			NumFree += FMath::CountBits64(*reinterpret_cast<uint64*>(CurPtr));
			CurPtr += sizeof(uint64);
		}

		while(CurPtr < BitmaskEnd - 1)
		{
			NumFree += FMath::CountBits(*CurPtr);
			CurPtr ++;
		}

		// handle last byte manually
		if ((NumBlocks & 0x7) == 0)
		{
			NumFree += FMath::CountBits(*CurPtr);
		}
		else
		{
			uint8 LastByte = *CurPtr;

			SIZE_T MaxIndexInLastByte = (NumBlocks & 0x7);
			for(SIZE_T Idx = 0; Idx < MaxIndexInLastByte; ++Idx)
			{
				NumFree += (LastByte & (1 << Idx)) ? 1 : 0;
			}
		}

		return NumFree;
	}

public:

	/** Returns true if we can allocate this much memory from this pool. */
	bool CanAllocateFromThisPool(SIZE_T Size)
	{
		return BlockSize >= Size;
	}

	/** Returns true if this allocation came from this pool. */
	bool WasAllocatedFromThisPool(void* Ptr, SIZE_T Size)
	{
		// this extra size check is largely redundant and this function is on a hot path
		return /*BlockSize >= Size &&*/ reinterpret_cast<SIZE_T>(Ptr) >= AlignedPoolStart && reinterpret_cast<SIZE_T>(Ptr) < AlignedPoolEnd;
	}

	bool IsEmpty() const
	{
		return NumFreeBlocks == NumBlocks;
	}

	/** Returns memory size that we can actually allocate from the pool (mostly for malloc stats) */
	uint64 GetAllocatableMemorySize() const
	{
		return NumFreeBlocks * BlockSize;
	}

	/** Returns overhead caused by allocating less than BlockSize (mostly for malloc stats) */
	uint64 GetOverheadSize() const
	{
		return (NumBlocks - NumFreeBlocks) * BlockSize - UsefulMemorySize;
	}

	void PrintDebugInfo()
	{
		printf("BlockSize: %llu NumAllocated/TotalBlocks = %llu/%llu\n", (uint64)BlockSize, (uint64)(NumBlocks - NumFreeBlocks), (uint64)NumBlocks);
	}

protected:

	/**
	 * Keeps a freed block committed if this pool and the global limit have room. Returns false if the caller must decommit it.
	 * Size is the size of the freed allocation: only that part of the block can be committed, because the block was either
	 * decommitted before the allocation or reused with its tail decommitted.
	 */
	bool TryKeepResident(void* Ptr, SIZE_T Size)
	{
		const int64 Limit = GMemoryPoolKeepAllFreeBlocksUntilFork ? MAX_int64 : GMemoryPoolResidentFreeLimit;
		if (Limit <= 0 || NumResidentFreeBlocks == MaxResidentFreeBlocks)
		{
			return false;
		}

		const uint32 BlockIndex = static_cast<uint32>((reinterpret_cast<SIZE_T>(Ptr) - AlignedPoolStart) / BlockSize);

		const int64 BlockBytes = static_cast<int64>(BlockSize);
		if (GMemoryPoolResidentFreeBytes.fetch_add(BlockBytes, std::memory_order_relaxed) + BlockBytes > Limit)
		{
			GMemoryPoolResidentFreeBytes.fetch_sub(BlockBytes, std::memory_order_relaxed);
			return false;
		}

		const SIZE_T CommittedSize = FMath::Min(Align(Size, FPlatformMemory::FPlatformVirtualMemoryBlock::GetCommitAlignment()), BlockSize);
		ResidentFreeBlocks[NumResidentFreeBlocks++] = FResidentFreeBlock{ BlockIndex, static_cast<uint32>(CommittedSize) };
		return true;
	}

	/**
	 * Takes the resident free block that faults in the fewest pages for an allocation of UsedSize bytes: the smallest one whose
	 * committed part covers UsedSize, or, if none does, the one with the largest committed part. Then makes exactly UsedSize
	 * bytes of the block committed.
	 */
	void* TakeResidentFreeBlock(SIZE_T UsedSize)
	{
		checkSlow(NumResidentFreeBlocks > 0);

		int32 SmallestCoveringIndex = INDEX_NONE;
		int32 LargestIndex = 0;
		for (int32 Index = 0; Index < NumResidentFreeBlocks; ++Index)
		{
			const SIZE_T Size = ResidentFreeBlocks[Index].CommittedSize;
			if (Size >= UsedSize && (SmallestCoveringIndex == INDEX_NONE || Size < ResidentFreeBlocks[SmallestCoveringIndex].CommittedSize))
			{
				SmallestCoveringIndex = Index;
			}
			if (Size > ResidentFreeBlocks[LargestIndex].CommittedSize)
			{
				LargestIndex = Index;
			}
		}
		const int32 BestIndex = SmallestCoveringIndex != INDEX_NONE ? SmallestCoveringIndex : LargestIndex;

		void* const Address = GetResidentFreeBlock(BestIndex);
		const SIZE_T CommittedSize = ResidentFreeBlocks[BestIndex].CommittedSize;
		ResidentFreeBlocks[BestIndex] = ResidentFreeBlocks[--NumResidentFreeBlocks];
		GMemoryPoolResidentFreeBytes.fetch_sub(static_cast<int64>(BlockSize), std::memory_order_relaxed);

		// Release the part past this allocation, which a fresh block would never fault in, or commit what the block lacks.
		if (UsedSize < CommittedSize)
		{
			VMBlock.DecommitByPtr(static_cast<uint8*>(Address) + UsedSize, CommittedSize - UsedSize);
		}
		else if (UsedSize > CommittedSize)
		{
			VMBlock.CommitByPtr(static_cast<uint8*>(Address) + CommittedSize, UsedSize - CommittedSize);
		}
		return Address;
	}
};

#endif