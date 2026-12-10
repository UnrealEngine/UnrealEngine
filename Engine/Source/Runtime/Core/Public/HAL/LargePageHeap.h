// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/RedBlackTree.h"
#include "PlatformMemory.h"
#include "PlatformMutex.h"
#include "SlotHeap.h"
#include "Templates/AlignmentTemplates.h"

#include <atomic>

// Size of the large page heap reservation. Should, probably, be decided in runtime based on RAM size
#ifndef UE_LARGE_PAGE_HEAP_RESERVATION_GB
#	define UE_LARGE_PAGE_HEAP_RESERVATION_GB 4
#endif

//
// FLargePageHeap is a one contiguous virtual memory block that uses 2mb memory pages for it's allocations
//
// 2MB pages are sub allocated with 4kb granularity - meaning 10b alloc will be 4kb and 6kb alloc will be 8kb.
// Best-fit placement with a preference for a lower address in case multiple exact fits are found.
// 32\64KB allocations are served from a specialized FSlotHeap allocator to tightly pack them together.
//
class FLargePageHeap
{
public:
	static constexpr uint32 AllocationGranularity = 4096;

	static constexpr uint64 ArenaReservationSize = Align(uint64(UE_LARGE_PAGE_HEAP_RESERVATION_GB) * 1024ull * 1024ull * 1024ull, FSlotHeap::LargePageSize);

	// Address space for the arena followed by the slot heap, which a platform can reserve up front and pass in
	static constexpr uint64 AddressSpaceSize = ArenaReservationSize + FSlotHeap::PlatformSlotHeapReservationSize;

	// InReservation is AddressSpaceSize bytes of 2MB aligned address space that the owner already reserved
	explicit FLargePageHeap(void* InReservation);

	bool Contains(const void* Ptr) const;

	void* Malloc(SIZE_T Size, uint32 Alignment = 4096);
	void  Free(void* Ptr);

	void* Realloc(void* Ptr, SIZE_T NewSize, uint32 Alignment = 4096);

	SIZE_T GetAllocationSize(const void* Ptr) const;

	// Usable size returned by Malloc(Size, Alignment)
	FORCEINLINE SIZE_T QuantizeSize(SIZE_T Size, uint32 Alignment) const
	{
		// The slot heap and the arena both return exactly the size rounded up to the granularity, whatever the alignment
		return UE::Memory::AlignSizeNoWrap(FMath::Max<SIZE_T>(Size, 1), AllocationGranularity);
	}

	// Decommit any free pages that are retained by the allocator
	void Trim();

	void GetMemStats(FPlatformHeapMemStats& Out) const;

	// Bytes retained in unused free memory pages that can be returned to kernel immediately.
	uint64 GetCachedFreeBytes() const;

	uint64 GetSlotHeapBaseAddress() const;

#if UE_PLATFORM_HEAP_VALIDATION
	// Walks every area by its boundary tags and checks them against the free area tree, per-page state and stats, then validates the slot heap.
	// O(areas + pages), fails a check on the first broken invariant.
	void Validate() const;
#endif

private:
	enum EPageState
	{
		Decommitted = 0,
		Committed = 1,
	};

	struct FPage
	{
		uint16 UsedSlots : 14;		    // num allocated slots in this page (max SlotsPerPage = 512, fits 14 bits); page is free when 0
		uint16 State : 1;				// EPageState
		uint16 FreeAreaStartsHere : 1;	// a free area's first slot is this page's first slot, so its RB node sits in-place of this page while committed
	};

	// Free area description, stored in place, sorted by Len in a Red-Black tree
	struct FFreeArea : public UE::Private::TRedBlackTreeIntrusiveNode<FFreeArea>
	{
		uint32 StartSlot;
		uint32 Len;
	};

	struct FFreeAreaKey
	{
		uint32 Len;
		uint32 StartSlot;
	};

	struct FFreeAreaCompare
	{
		static FORCEINLINE int Less(const FFreeArea* A, const FFreeArea* B)
		{
			// Sort by length or by lower address if length is equal
			return (A->Len != B->Len) ? (A->Len < B->Len) : (A->StartSlot < B->StartSlot);
		}

		static FORCEINLINE bool Equal(const FFreeArea* A, const FFreeArea* B)
		{
			return A->Len == B->Len && A->StartSlot == B->StartSlot;
		}
	};

	struct FFreeAreaKeyComparator
	{
		FORCEINLINE int Less(const FFreeArea* Node, const FFreeAreaKey& Key) const
		{
			return (Node->Len != Key.Len) ? (Node->Len < Key.Len) : (Node->StartSlot < Key.StartSlot);
		}

		FORCEINLINE bool Equal(const FFreeArea* Node, const FFreeAreaKey& Key) const
		{
			return Node->Len == Key.Len && Node->StartSlot == Key.StartSlot;
		}
	};

	UE::Private::TRedBlackTree<FFreeArea, FFreeAreaCompare> FreeAreas;

	FPlatformMemory::FPlatformVirtualMemoryBlock MemoryBlock;
	uint8* Base = nullptr;
	uint32 NumSlots = 0;
	uint32 NumPages = 0;

	// Metadata
	// Per slot 1 byte value to store the vm area's (either free or allocated) length. Written at both ends. Encoded:
	//   bit 7 (SlotAllocFlag) = 1 allocated, 0 free
	//   bit 6 (SlotWideFlag)  = 1 => length does not fit in 6 bits; so a full 32-bit length is stored instead
	//   bits[5:0]             = length in slots (1..63) when SlotWideFlag is clear
	static constexpr uint8  SlotAllocFlag    = 0x80;
	static constexpr uint8  SlotWideFlag     = 0x40;
	static constexpr uint8  SlotLenMask      = 0x3F;
	static constexpr uint32 SlotMaxNarrowLen = SlotLenMask;   // 63 slots inline; longer areas escape to wide
	uint8* SlotAllocatedLen = nullptr;
	// Per large page state
	FPage* Pages = nullptr;
	// One RB-node slot per FPage. Holds the node for a free area whose start page is decommitted
	FFreeArea* NodeBackupPool = nullptr;

	mutable UE::FPlatformRecursiveMutex Mutex;

	// For dense 32KB/64KB allocations only
	FSlotHeap SlotHeap;

	// Amount of memory retained in the allocator that can be immediately returned to the kernel
	// Committed 2MB pages with no used slots. Written under Mutex, read lock-free by GetCachedFreeBytes: platform stats query it while holding the page cache lock, which a commit under Mutex also takes
	std::atomic<uint32> NumCachedFreePages = 0;

#if UE_PLATFORM_HEAP_STATS
	uint32 NumCommittedPages = 0;	// committed 2MB pages, metadata included
	uint32 NumAllocatedSlots = 0;	// live allocated 4KB slots (sub-page waste tracking)
#endif

	// Page range that are allocated in the OnSlotsAllocated [First, Past).
	// A CommitByPtr can fail and reentrantly call Trim on this same thread.
	// Trim must not decommit a page whose per-page bookkeeping this allocation has not finished, so it skips this range.
	// Empty (0, 0) when no allocation is in flight.
	uint32 CurrentAllocFirstPage = 0;
	uint32 CurrentAllocPastPage = 0;

#if ENABLE_LOW_LEVEL_MEM_TRACKER
	// LLM change collected under Mutex while an allocation commits pages or Trim decommits them. Trim never reports it.
	// LLM can allocate under its own locks, so the next allocation or free reports it once Mutex is released.
	int32 PendingLLMDeltaPages = 0;
#endif

	void Init(void* InReservation);

	void AddFreeArea(uint32 StartSlot, uint32 Len);
	void RemoveFreeArea(FFreeArea* FreeArea);

	FFreeArea* GetFreeArea(uint32 StartSlot) const;

	// Finds best fit area that satisfies requirements with priority for lowest address for equally good entries.
	// bFromTop places the allocation at the high end of the reserved address space to segregate large allocations from small.
	FFreeArea* FindFit(uint32 NeedSlots, uint32 AlignSlots, uint32& OutPos, bool bFromTop);

	// Allocate memory from FreeArea [Pos, Pos+NeedSlots) and return head/tail remainders to the FreeAreas tree.
	void* AllocateAt(FFreeArea* FreeArea, uint32 Pos, uint32 NeedSlots);

	// Coalesce a just-freed region with its free neighbours; updates params with the merged area's extents.
	void CoalesceFreeRegion(uint32& Start, uint32& Len);

	void OnSlotsAllocated(uint32 StartSlot, uint32 Count);
	void OnSlotsFreed(uint32 StartSlot, uint32 Count);

	void* AllocSlots(uint32 NeedSlots, uint32 AlignSlots, bool bFromTop);

	void* AllocInternal(SIZE_T Size, uint32 Alignment);
	void  FreeInternal(void* Ptr);
	void  ShrinkAllocation(void* Ptr, SIZE_T NewSize);
	bool  TryGrowAllocationInplace(void* Ptr, SIZE_T NewSize);
	SIZE_T GetAllocationSizeInternal(const void* Ptr) const;

	uint32 PtrToSlot(const void* Ptr) const;
	uint32 SlotToPage(uint32 Slot) const;
	uint8* SlotToPtr(uint32 Slot) const;

	bool IsSlotAllocated(uint32 Slot) const;
	void MarkSlotAllocated(uint32 StartSlot, uint32 Len);
	// Write the boundary tags at both ends of an area. AllocBits is SlotAllocFlag for a live allocation, 0 for a free area.
	void WriteAreaTags(uint32 StartSlot, uint32 Len, uint8 AllocTag = 0);
	// Read an area's length from its START slot; the AtEnd variant reads it from the END slot (left-neighbour coalescing).
	uint32 GetSlotAllocationLen(uint32 StartSlot) const;
	uint32 GetSlotAllocationLenAtEnd(uint32 EndSlot) const;
};
