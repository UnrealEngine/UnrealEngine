// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "CoreTypes.h"
#include "HAL/MemoryBase.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTLS.h"
#include "HAL/UnrealMemory.h"

#ifndef WITH_MALLOC_STOMP2
#define WITH_MALLOC_STOMP2 WITH_EDITOR && PLATFORM_WINDOWS
#endif
#if WITH_MALLOC_STOMP2
#include <atomic>

// Size in GB of a single VA block. 0 = multi-block 32 TB reservation; non-zero = one block of this size with VA ring-buffer reuse.
#ifndef MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
#define MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB 0
#endif

/**
 * Stomp memory allocator support should be enabled in Core.Build.cs.
 * Run-time validation should be enabled using '-stomp2malloc' command line argument.
 */

/**
 * Stomp memory allocator. It helps find the following errors:
 * - Read or writes off the end of an allocation.
 * - Read or writes off the beginning of an allocation.
 * - Read or writes after freeing an allocation. 
 */
class FMallocStomp2 final : public FMalloc
{
private:
	const SIZE_T PageSize;

public:
	struct FAddressSpaceStompDataBlockRangeEntry
	{
		uint64	StartAddress;
		uint64	EndAddress;
		int		StartIndex;
		int		EndIndex;
	};



	struct FAddressSpaceStompDataBlock
	{
#if MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
		// Single fixed-size block; the ring buffer reuses freed VA once the block is full.
		static constexpr SIZE_T VirtualAddressSpaceToReserve = SIZE_T(MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB) * 1024LL * 1024LL * 1024LL;
		static constexpr bool bRingBuffer = true;
#else
		static constexpr SIZE_T VirtualAddressSpaceToReserve = 1024LL * 1024LL * 1024LL * 64LL; // 64 GB blocks
		static constexpr bool bRingBuffer = false;
#endif
		std::atomic<uint64>	CurrentAddress;
		uint64	StartAddress;
		uint64	EndAddress;
		SIZE_T	Size;
		FPlatformMemory::FPlatformVirtualMemoryBlock Block;

#if MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
		// Mirrors OS commit state at page granularity so the ring wrap can tell a live slot from reusable VA
		// without an IsCommitted() syscall. One atomic bit per page: 1 = committed, 0 = free. PageSizeForBits
		// is the OS commit granularity (a runtime const, not constexpr), set once in Init.
		std::atomic<uint64>*	CommittedPageBits = nullptr;
		SIZE_T					PageSizeForBits = 0;

		// Claims the slot's pages [Offset, Offset+NumBytes). Returns false if its first page is already committed - the
		// ring wrapped onto a slot another thread still holds in-flight. With a uniform fixed stride two allocations
		// either share that first page (one wins the atomic) or are fully disjoint, so winning the first page claims the
		// whole slot and the remaining pages are ours alone to mark uncontended. The 1-page case skips the loop entirely.
		bool TryMarkPages(uint64 Offset, uint64 NumBytes)
		{
			const uint64 NumPages = Size / PageSizeForBits;
			const uint64 FirstPage = Offset / PageSizeForBits;
			uint64 LastPage = (Offset + NumBytes) / PageSizeForBits; // exclusive
			if (LastPage > NumPages)
			{
				LastPage = NumPages;
			}

			const uint64 FirstMask = uint64(1) << (FirstPage & 63);
			if ((CommittedPageBits[FirstPage >> 6].fetch_or(FirstMask, std::memory_order_acq_rel) & FirstMask) != 0)
			{
				return false;
			}
			for (uint64 Page = FirstPage + 1; Page < LastPage; ++Page)
			{
				CommittedPageBits[Page >> 6].fetch_or(uint64(1) << (Page & 63), std::memory_order_release);
			}
			return true;
		}

		void ClearPages(uint64 Offset, uint64 NumBytes)
		{
			const uint64 NumPages = Size / PageSizeForBits;
			const uint64 FirstPage = Offset / PageSizeForBits;
			uint64 LastPage = (Offset + NumBytes) / PageSizeForBits; // exclusive
			if (LastPage > NumPages)
			{
				LastPage = NumPages;
			}
			if (LIKELY(LastPage - FirstPage == 1))
			{
				CommittedPageBits[FirstPage >> 6].fetch_and(~(uint64(1) << (FirstPage & 63)), std::memory_order_release);
				return;
			}
			for (uint64 Page = FirstPage; Page < LastPage; ++Page)
			{
				CommittedPageBits[Page >> 6].fetch_and(~(uint64(1) << (Page & 63)), std::memory_order_release);
			}
		}

		bool IsPageCommitted(uint64 Addr) const
		{
			const uint64 Page = (Addr - StartAddress) / PageSizeForBits;
			return (CommittedPageBits[Page >> 6].load(std::memory_order_acquire) & (uint64(1) << (Page & 63))) != 0;
		}
#endif

		bool Init()
		{
			SIZE_T SizeToTryAndReserve = VirtualAddressSpaceToReserve;
#if UE_USE_VERYLARGEPAGEALLOCATOR
			// We have to make sure we always reserves the amount of memory that's not multiple of 2 MB as it causes issues on platforms with transparent large pages
			SizeToTryAndReserve += 128;
#endif

#if MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
			Block = FPlatformMemory::FPlatformVirtualMemoryBlock::AllocateVirtual(SizeToTryAndReserve);
			StartAddress = (uint64)Block.GetVirtualPointer();
			if (StartAddress == 0)
			{
				// Some platforms return a null block instead of fataling on VA exhaustion; a zero StartAddress
				// would make IsPartOf claim [0, Size) and misroute every pointer.
				return false;
			}
			EndAddress = StartAddress + VirtualAddressSpaceToReserve;
			Size = VirtualAddressSpaceToReserve;
			CurrentAddress = StartAddress;
			return true;
#else
			// if we can't reserve the full size, half the size and try again as long as we are over 1GB
			while (SizeToTryAndReserve >= 1024LL * 1024LL * 1024LL)
			{
				Block = FPlatformMemory::FPlatformVirtualMemoryBlock::AllocateVirtual(SizeToTryAndReserve);
				if (Block.GetVirtualPointer())
				{
					StartAddress = (uint64)Block.GetVirtualPointer();
					EndAddress = StartAddress + SizeToTryAndReserve;
					Size = SizeToTryAndReserve;
					CurrentAddress = StartAddress;
					return true;
				}
				SizeToTryAndReserve /= 2;
			}
			return false;
#endif
		}

		// Reserves the next fixed-stride slot and commits [CommitOffset, CommitOffset+CommitBytes) within it (offsets
		// relative to the slot base). Returns the committed-region base, or nullptr on VA exhaustion. Commit quota must
		// be reserved by the caller. A uniform SlotStride keeps the ring a non-overlapping grid.
		void* Malloc(uint64 SlotStride, uint64 CommitOffset, uint64 CommitBytes)
		{
			const int32 MaxScans = bRingBuffer ? 2 : 1;
			int32 Scans = 0;

			while (Scans < MaxScans)
			{
				// Relaxed is sufficient: this cursor only hands out distinct slot offsets (RMW atomicity guarantees
				// uniqueness), and the actual slot-reuse synchronization is carried by CommittedPageBits.
				uint64 Ret = CurrentAddress.fetch_add(SlotStride, std::memory_order_relaxed);

				if (Ret + SlotStride > EndAddress)
				{
					if (!bRingBuffer)
					{
						return nullptr;
					}
					uint64 Expected = Ret + SlotStride;
					CurrentAddress.compare_exchange_strong(Expected, StartAddress, std::memory_order_relaxed);
					++Scans;
					continue;
				}

				const uint64 CommitStart = (Ret - StartAddress) + CommitOffset;

#if MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
				// Claim the slot's pages before committing; if the ring wrapped onto a slot still held in-flight, bail.
				if (!TryMarkPages(CommitStart, CommitBytes))
				{
					continue;
				}
#endif
				Block.Commit(CommitStart, CommitBytes);
				return (void*)(Ret + CommitOffset);
			}
			return nullptr;
		}

		void Free(void* InPtr, SIZE_T InSize)
		{
			// Decommit first so a use-after-free faults; only then release the pages so the slot can be reused.
			// Clearing before the decommit would let another thread re-commit the slot mid-teardown.
			Block.Decommit((uint64)InPtr - StartAddress, InSize);
#if MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
			ClearPages((uint64)InPtr - StartAddress, InSize);
#endif
		}
	};


private:
	static constexpr SIZE_T TargetAddressSpaceToReserve = 1024LL * 1024LL * 1024LL * 1024LL * 32LL; // how much address space we will try and reserve, 32 TB


#if MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
	static constexpr SIZE_T MaxAddressSpaceStompDataBlocks = 1;
#else
	static constexpr SIZE_T MaxAddressSpaceStompDataBlocks = 4096; // this * VirtualAddressSpaceToReserve is how much address space we will try and allocate
#endif

	std::atomic<int64> CurrentAddressSpaceStompDataBlockIndex;
	FAddressSpaceStompDataBlock		AddressSpaceStompDataBlocks[MaxAddressSpaceStompDataBlocks];

	int NumberOfRangeEntries;
	FAddressSpaceStompDataBlockRangeEntry AddressSpaceStompDataBlocksRangeEntries[MaxAddressSpaceStompDataBlocks];

	FMalloc* UsedMalloc;

	int IsPartOf(void* InPtr);
	int FindAddressSpaceStompDataBlockIndex(void* InPtr, int Index);

	// Fixed committed-region size for a tracked allocation, derived from the (frozen) MaxSize. Drives the slot stride
	// and, for underrun, the offset of the trailing size record. Must match between Malloc and Free.
	uint64 ComputeMaxFootprint() const;


	/** If true (the default) the allocator focuses on overruns; set false to focus on underruns instead. */
	const bool bUseOverrunMode;


public:
	// FMalloc interface.
	FMallocStomp2(FMalloc* InMalloc, const bool InUseOverrunMode = true);

	/**
	 * Allocates a block of a given number of bytes of memory with the required alignment.
	 * In the process it commits the allocation's footprint plus one guard page that is left
	 * unmapped, so an access past the allocation (overrun mode) or before it (underrun mode)
	 * faults. The allocation is seated against that guard page.
	 *
	 * @param Size Size in bytes of the memory block to allocate.
	 * @param Alignment Alignment in bytes of the memory block to allocate.
	 * @return A pointer to the beginning of the memory block.
	 */
	virtual void* Malloc(SIZE_T Size, uint32 Alignment) override;

	virtual void* TryMalloc(SIZE_T Size, uint32 Alignment) override;

	/**
	 * Changes the size of the memory block pointed to by OldPtr.
	 * The function may move the memory block to a new location.
	 *
	 * @param OldPtr Pointer to a memory block previously allocated with Malloc. 
	 * @param NewSize New size in bytes for the memory block.
	 * @param Alignment Alignment in bytes for the reallocation.
	 * @return A pointer to the reallocated memory block, which may be either the same as ptr or a new location.
	 */
	virtual void* Realloc(void* InPtr, SIZE_T NewSize, uint32 Alignment) override;

	virtual void* TryRealloc(void* InPtr, SIZE_T NewSize, uint32 Alignment) override;

	/**
	 * Frees a memory allocation, decommitting its footprint so later accesses fault.
	 *
	 * @param InPtr Pointer of the data to free.
	 */
	virtual void Free(void* InPtr) override;

	/**
	 * If possible determine the size of the memory allocated at the given address.
	 *
	 * @param Original - Pointer to memory we are checking the size of
	 * @param SizeOut - If possible, this value is set to the size of the passed in pointer
	 * @return true if succeeded
	 */
	virtual bool GetAllocationSize(void *Original, SIZE_T &SizeOut) override;

	/**
	 * Dumps details about all allocations to an output device
	 *
	 * @param Ar	[in] Output device
	 */
	virtual void DumpAllocatorStats( FOutputDevice& Ar ) override
	{
		// No meaningful stats to dump.
	}

	/**
	 * Validates the allocator's heap
	 */
	virtual bool ValidateHeap() override
	{
		// Nothing to do here since validation happens as data is accessed
		// through page protection.
		return true;
	}

	virtual const TCHAR* GetDescriptiveName() override
	{
		return TEXT( "Stomp2" );
	}

	virtual bool IsInternallyThreadSafe() const override
	{
		// Stomp allocator 2 is thread-safe
		return true;
	}

	static FMalloc* OverrideIfEnabled(FMalloc* InUsedAlloc, const TCHAR* CommandLine = nullptr);

	void Init();


	static uint32 DisableTlsSlot;


	/** We don't handle allocations smaller than this size. */
	static SIZE_T MinSize;
	/** We don't handle allocations larger than this size. */
	static SIZE_T MaxSize;
};


/**
 * Implements a scoped disabling of the stomp allocator 2
 *
 * We use this when we need to make a memory allocation that we don't want/need to track
 * 
 */
class FScopeDisableMallocStomp2
{
public:

	/**
	 * Constructor that increments the TLS disables stomallocator2 counter
	 */
	FScopeDisableMallocStomp2()
	{
		uint64 DisableCounter = (uint64)FPlatformTLS::GetTlsValue(FMallocStomp2::DisableTlsSlot);
		++DisableCounter;
		FPlatformTLS::SetTlsValue(FMallocStomp2::DisableTlsSlot, (void*)DisableCounter);
	}

	/** Destructor that performs a decrement on the TLS disable stomallocator2 counter */
	~FScopeDisableMallocStomp2()
	{
		uint64 DisableCounter = (uint64)FPlatformTLS::GetTlsValue(FMallocStomp2::DisableTlsSlot);
		--DisableCounter;
		FPlatformTLS::SetTlsValue(FMallocStomp2::DisableTlsSlot, (void*)DisableCounter);
	}
};

extern CORE_API FMallocStomp2* GMallocStomp2;
extern CORE_API bool GMallocStomp2Enabled;

#endif	//WITH_MALLOC_STOMP2