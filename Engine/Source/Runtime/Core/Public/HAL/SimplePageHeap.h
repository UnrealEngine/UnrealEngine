// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "PlatformMemory.h"
#include "PlatformMutex.h"
#include "SlotHeap.h"
#include "Runtime/Core/Private/HAL/PtrToRecordTable.h"


//
// FSimplePageHeap is a non-caching heap that allocates memory in OS pages
//
// It uses FSlotHeap for packed 32\64KB allocations. Everything else is allocated from a kernel directly via page allocations.
// Nothing is cached. Metadata is keyed by the pointer in a side hash table, just like in MB2\MB3 for large allocations, see TPtrToRecordTable.
//
class FSimplePageHeap
{
public:
	static constexpr uint32 AllocationGranularity = 4096;

	// Linear metadata arena for the slot heap metadata and the record table
	static constexpr uint64 MetaDataReserveBytes = 64 * 1024 * 1024;

	// Address space for the slot heap followed by the metadata arena, which a platform can reserve up front and pass in.
	// Page path allocations are not part of it, they still come from AllocateVirtual.
	static constexpr uint64 AddressSpaceSize = FSlotHeap::PlatformSlotHeapReservationSize + MetaDataReserveBytes;

	// InReservation is AddressSpaceSize bytes of 2MB aligned address space that the owner already reserved.
	explicit FSimplePageHeap(void* InReservation);

	bool Contains(const void* Ptr) const;

	void* Malloc(SIZE_T Size, uint32 Alignment = AllocationGranularity);
	void  Free(void* Ptr);

	void* Realloc(void* Ptr, SIZE_T NewSize, uint32 Alignment = AllocationGranularity);

	SIZE_T GetAllocationSize(const void* Ptr) const;

	// Usable size returned by Malloc(Size, Alignment)
	FORCEINLINE SIZE_T QuantizeSize(SIZE_T Size, uint32 Alignment) const
	{
		Size = UE::Memory::AlignSizeNoWrap(FMath::Max<SIZE_T>(Size, 1), AllocationGranularity);

		// A slot class returns exactly its size. When the slot heap has no 64KB slot, the page path returns at least as much.
		if ((Size == FSlotHeap::MinAllocSize || Size == FSlotHeap::MaxAllocSize) && Alignment <= FSlotHeap::MaxAllocSize)
		{
			return Size;
		}

		return UE::Memory::AlignSizeNoWrap(Size, PageSize);
	}

	void Trim();

	void GetMemStats(FPlatformHeapMemStats& Out) const;

	// Bytes retained in unused free memory pages that can be returned to kernel immediately.
	uint64 GetCachedFreeBytes() const;

	uint64 GetSlotHeapBaseAddress() const;

#if UE_PLATFORM_HEAP_VALIDATION
	// Checks every page allocation record for range, overlap and stats, then validates the record table and the slot heap.
	// Cost grows with the reserved bytes of live page allocations, fails a check on the first broken invariant.
	void Validate() const;
#endif

private:
	//Info about page allocation. We can reduce it by 2x if we pack data
	struct FPageAlloc
	{
		uint32 CommitPages = 0;	// pages committed at Ptr, so PageSize * CommitPages is the allocation's usable size
		uint32 VMPages = 0;		// FPlatformVirtualMemoryBlock page count, needed to rebuild the block that Free releases
	};

	void* AllocPages(SIZE_T Size, uint32 Alignment);
	bool  FreePages(void* Ptr);

	UE::Memory::TPtrToRecordTable<FPageAlloc> PageAllocs;

	// For dense 32KB/64KB allocations only
	FSlotHeap SlotHeap;

	uint32 PageSize = 0;

	mutable UE::FPlatformRecursiveMutex Mutex;

	// Serialises the creation of record chunks, so their memory can be committed with Mutex released. Taken before Mutex, never after it.
	UE::FPlatformRecursiveMutex MetaDataMutex;

#if UE_PLATFORM_HEAP_STATS
	uint64 NumCommittedPageBytes = 0;	// live committed bytes on the page path
	uint32 NumPageAllocs = 0;
#endif
};
