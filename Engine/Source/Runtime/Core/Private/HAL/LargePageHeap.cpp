// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/LargePageHeap.h"
#include "HAL/SlotHeap.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Async/UniqueLock.h"
#include "CoreGlobals.h"
#include "Logging/LogMacros.h"
#include "HAL/LowLevelMemTracker.h"


// Move any power of two allocation above this threshold to the top address range of the reservation
#ifndef UE_LARGE_PAGE_HEAP_TOPDOWN_THRESHOLD_KB
#	define UE_LARGE_PAGE_HEAP_TOPDOWN_THRESHOLD_KB 128
#endif

static constexpr uint32 LargePageSize = FSlotHeap::LargePageSize;
static constexpr uint32 AllocationGranularity = FLargePageHeap::AllocationGranularity;
static constexpr uint32 SlotsPerPage = LargePageSize / AllocationGranularity;    // 512
static constexpr uint32 InvalidPage = FSlotHeap::InvalidPage;

static constexpr uint32 LargePageHeapTopDownThresholdBytes = UE_LARGE_PAGE_HEAP_TOPDOWN_THRESHOLD_KB * 1024;
static constexpr uint64 LargePageHeapReservationSize = FLargePageHeap::ArenaReservationSize;

static_assert(LargePageHeapReservationSize <= uint64(AllocationGranularity) * uint64(UINT32_MAX));


// Power of two blocks that are >= LargePageHeapTopDownThresholdBytes should be allocated top down to reduce fragmentation
static FORCEINLINE bool ShouldAllocateTopDown(SIZE_T Size)
{
	return Size >= LargePageHeapTopDownThresholdBytes && FMath::IsPowerOfTwo(Size);
}

// A platform memory profiler has no resize event, so a block resized in place is reported as a free followed by an allocation
static FORCEINLINE void TrackResizeInPlace(void* Ptr, SIZE_T OldSize, SIZE_T NewSize)
{
	if (NewSize != OldSize)
	{
		FPlatformMemory::TrackPlatformHeapFree(Ptr);
		FPlatformMemory::TrackPlatformHeapAlloc(Ptr, NewSize);
	}
}

FLargePageHeap::FLargePageHeap(void* InReservation)
	: SlotHeap((uint8*)InReservation + LargePageHeapReservationSize)
{
	Init(InReservation);
}

void FLargePageHeap::Init(void* InReservation)
{
	const uint32 VMPages = uint32(LargePageHeapReservationSize / FPlatformMemory::FPlatformVirtualMemoryBlock::GetVirtualSizeAlignment());
	MemoryBlock = FPlatformMemory::FPlatformVirtualMemoryBlock(InReservation, VMPages);
	Base = (uint8*)MemoryBlock.GetVirtualPointer();
	if (!Base)
	{
		UE_LOGF(LogMemory, Fatal, "Failed to reserve %u GB of memory for large page heap allocator", UE_LARGE_PAGE_HEAP_RESERVATION_GB);
		return;
	}
	checkf(IsAligned(Base, LargePageSize), TEXT("FLargePageHeap reservation must be 2MB aligned"));

	NumSlots = uint32(LargePageHeapReservationSize / AllocationGranularity);
	NumPages = uint32(LargePageHeapReservationSize / LargePageSize);

	const uint32 SlotsLenBytes   = NumSlots * sizeof(uint8);
	const uint32 PagesBytes      = NumPages * sizeof(FPage);
	const uint32 NodePoolBytes   = NumPages * sizeof(FFreeArea);
	const uint32 PagesDataOffset = Align(SlotsLenBytes, 16);
	const uint32 NodePoolOffset  = Align(PagesDataOffset + PagesBytes, 16);
	const uint32 ArenaMetaSize   = NodePoolOffset + NodePoolBytes;

	const uint64 SlotMetaOffset  = Align(ArenaMetaSize, 16);
	const uint64 SlotMetaBytes   = FSlotHeap::GetMetaDataSize();
	const uint64 TotalMetaSize   = SlotMetaOffset + SlotMetaBytes;

	// Commit the whole 2MB pages spanning the metadata; reserve its slots (rounded up to 4KB) out of the free range.
	const uint32 MetaEndSlot = uint32((TotalMetaSize + AllocationGranularity - 1) / AllocationGranularity);
	const uint32 MetaPages   = uint32((TotalMetaSize + LargePageSize - 1) / LargePageSize);
	const SIZE_T CommitSize = SIZE_T(MetaPages) * LargePageSize;
	MemoryBlock.CommitByPtr(Base, CommitSize);

	UE_PLATFORM_HEAP_UPDATE_STATS(NumCommittedPages += MetaPages);
	UE_PLATFORM_HEAP_UPDATE_STATS(NumAllocatedSlots += MetaEndSlot);

	SlotAllocatedLen = (uint8*)(Base);
	Pages            = (FPage*)(Base + PagesDataOffset);
	NodeBackupPool   = (FFreeArea*)(Base + NodePoolOffset);

	FMemory::Memzero(Base, ArenaMetaSize);   // FSlotHeap zeroes/sets its own slice in Init
	static_assert((uint8)EPageState::Decommitted == 0, "Memzero relies on Decommitted == 0");

	// Mark the metadata pages committed and used and tag the reserved slots as allocated so the first free area cannot coalesce left into metadata.
	for (uint32 p = 0; p < MetaPages; ++p)
	{
		Pages[p].State     = EPageState::Committed;
		Pages[p].UsedSlots = uint16(FMath::Min(MetaEndSlot, (p + 1) * SlotsPerPage) - p * SlotsPerPage);
	}
	MarkSlotAllocated(0, MetaEndSlot);

	// Everything past the reserved metadata slots is free, including the tail of the last metadata page.
	AddFreeArea(MetaEndSlot, NumSlots - MetaEndSlot);

	SlotHeap.InitMetadata(Base + SlotMetaOffset, SlotMetaBytes);

	// Update LLM after SlotHeap was constructed
	UE::Memory::ReportPlatformHeapMemoryToLLM(int64(CommitSize));
}

FLargePageHeap::FFreeArea* FLargePageHeap::GetFreeArea(uint32 StartSlot) const
{
	// In-place while the start page is committed or in NodeBackupPool for that page if start page is decommitted.
	const uint32 PageIndex = SlotToPage(StartSlot);
	return (Pages[PageIndex].State == EPageState::Committed) ? (FFreeArea*)SlotToPtr(StartSlot) : &NodeBackupPool[PageIndex];
}

bool FLargePageHeap::Contains(const void* Ptr) const
{
	return ((const uint8*)Ptr >= Base && (const uint8*)Ptr < Base + LargePageHeapReservationSize) || SlotHeap.Contains(Ptr);
}

uint64 FLargePageHeap::GetSlotHeapBaseAddress() const
{
	return SlotHeap.GetBaseAddress();
}

void FLargePageHeap::AddFreeArea(uint32 StartSlot, uint32 Len)
{
	check(Len > 0);

	// Boundary tags store area's len at both ends. This facilitates O(1) merging of free areas on free
	WriteAreaTags(StartSlot, Len);

	// A free area should have a committed page or be page aligned, so we know it is stored in NodeBackupPool
	checkSlow(Pages[SlotToPage(StartSlot)].State == EPageState::Committed || IsAligned(StartSlot, SlotsPerPage));

	FFreeArea* Area = GetFreeArea(StartSlot);
	Area->Reset();   // clear tree links and colour before insertion
	Area->StartSlot = StartSlot;
	Area->Len       = Len;
	FreeAreas.Insert(Area);

	// Record that a free area starts at this page's first slot. Trim code needs this to move out FFreeArea from this page into NodeBackupPool as this page will be decommitted
	if (IsAligned(StartSlot, SlotsPerPage))
	{
		Pages[SlotToPage(StartSlot)].FreeAreaStartsHere = 1;
	}
}

void FLargePageHeap::RemoveFreeArea(FFreeArea* FreeArea)
{
	if (IsAligned(FreeArea->StartSlot, SlotsPerPage))
	{
		Pages[SlotToPage(FreeArea->StartSlot)].FreeAreaStartsHere = 0;
	}

	FreeAreas.RemoveNode(FreeArea);
}

FLargePageHeap::FFreeArea* FLargePageHeap::FindFit(uint32 NeedSlots, uint32 AlignSlots, uint32& OutPos, bool bFromTop)
{
	// The first RB tree search finds the best fitting length and while loop validates that it can satisfy alignment requirements.
	// If that area doesn't fit - we iterate the tree via node's Next pointer. Since the tree is ordered by Len, Next will point to Node with Len >= NeedSlots

	FFreeArea* Area = FreeAreas.LowerBound(FFreeAreaKey{ NeedSlots, 0 }, FFreeAreaKeyComparator());

	while (Area)
	{
		const uint32 AreaStart = Area->StartSlot;
		const uint32 AreaEnd   = AreaStart + Area->Len;

		if (bFromTop)
		{
			// Place at the high end so large allocations cluster at the top of the reservation, away from small ones.
			// AreaEnd - NeedSlots cannot underflow: the tree lookup guarantees Area->Len >= NeedSlots, so it is >= AreaStart.
			OutPos = AlignDown(AreaEnd - NeedSlots, AlignSlots);
			if (OutPos >= AreaStart)
			{
				return Area;
			}
		}
		else
		{
			OutPos = Align(AreaStart, AlignSlots);
			if (OutPos + NeedSlots <= AreaEnd)
			{
				return Area;
			}
		}

		Area = Area->Next();
	}

	return nullptr;
}

void* FLargePageHeap::AllocateAt(FFreeArea* FreeArea, uint32 Pos, uint32 NeedSlots)
{
	const uint32 AreaStart = FreeArea->StartSlot;
	const uint32 AreaEnd   = AreaStart + FreeArea->Len;
	RemoveFreeArea(FreeArea);

	const uint32 End = Pos + NeedSlots;

	MarkSlotAllocated(Pos, NeedSlots);
	OnSlotsAllocated(Pos, NeedSlots);

	// Split area and add empty leftovers back to the tree
	if (Pos > AreaStart)
	{
		AddFreeArea(AreaStart, Pos - AreaStart);
	}
	if (End < AreaEnd)
	{
		AddFreeArea(End, AreaEnd - End);
	}

	return SlotToPtr(Pos);
}

void FLargePageHeap::CoalesceFreeRegion(uint32& Start, uint32& Len)
{
	// Merge with left neighboring area
	if (Start > 0)
	{
		const uint32 LeftAreaEndSlot = Start - 1;
		if (!IsSlotAllocated(LeftAreaEndSlot))
		{
			const uint32 LeftLen   = GetSlotAllocationLenAtEnd(LeftAreaEndSlot);
			const uint32 LeftStart = Start - LeftLen;
			RemoveFreeArea(GetFreeArea(LeftStart));
			Start = LeftStart;
			Len += LeftLen;
		}
	}

	const uint32 RightAreaStartSlot = Start + Len;
	if (RightAreaStartSlot < NumSlots)
	{
		if (!IsSlotAllocated(RightAreaStartSlot))
		{
			const uint32 RightLen = GetSlotAllocationLen(RightAreaStartSlot);
			RemoveFreeArea(GetFreeArea(RightAreaStartSlot));
			Len += RightLen;
		}
	}
}

void FLargePageHeap::OnSlotsAllocated(uint32 StartSlot, uint32 Count)
{
	const uint32 EndSlot = StartSlot + Count;
	uint32 Slot = StartSlot;

	UE_PLATFORM_HEAP_UPDATE_STATS(NumAllocatedSlots += Count);

	// Fence off the pages this allocation is committing as A CommitByPtr below can fail and reentrantly invoke Trim on this thread.
	// Without the fence Trim could decommit a committed-cached page in this range before its UsedSlots is bumped, which would both double-count NumCachedFreePages and leave the page Decommitted-but-used.
	CurrentAllocFirstPage = SlotToPage(StartSlot);
	CurrentAllocPastPage  = SlotToPage(EndSlot - 1) + 1;

	uint32 CommitAreaFirstPage = InvalidPage;
	uint32 CommitAreaPastPage  = 0;

	auto CommitArea = [&]()
	{
		if (CommitAreaFirstPage != InvalidPage)
		{
			const uint32 CommitPages = CommitAreaPastPage - CommitAreaFirstPage;
			const SIZE_T Size = SIZE_T(CommitPages) * LargePageSize;
			// The full commit runs under Mutex, because these pages are already part of a half carved allocation and may be shared with others.
			// A failure reenters Trim on this thread, which skips the fenced pages and then takes the slot heap mutex.
			MemoryBlock.CommitByPtr(Base + uint64(CommitAreaFirstPage) * LargePageSize, Size);
			LLM(PendingLLMDeltaPages += CommitPages);
			UE_PLATFORM_HEAP_UPDATE_STATS(NumCommittedPages += CommitPages);
			CommitAreaFirstPage = InvalidPage;
		}
	};

	while (Slot < EndSlot)
	{
		const uint32 PageIndex = SlotToPage(Slot);
		const uint32 PageEnd   = PageIndex * SlotsPerPage + SlotsPerPage;
		const uint32 Slice     = FMath::Min(PageEnd, EndSlot) - Slot;

		if (Pages[PageIndex].State == EPageState::Decommitted)
		{
			Pages[PageIndex].State = EPageState::Committed;
			if (CommitAreaFirstPage == InvalidPage)
			{
				CommitAreaFirstPage = PageIndex;
			}
			CommitAreaPastPage = PageIndex + 1;
		}
		else
		{
			CommitArea();
			if (Pages[PageIndex].UsedSlots == 0)
			{
				// Committed-but-empty (cached) page leaves the cached set as its first slot becomes used.
				NumCachedFreePages.fetch_sub(1, std::memory_order_relaxed);
			}
		}

		Pages[PageIndex].UsedSlots += uint16(Slice);
		Slot = PageEnd;
	}

	CommitArea();

	CurrentAllocFirstPage = 0;
	CurrentAllocPastPage = 0;
}

void FLargePageHeap::OnSlotsFreed(uint32 StartSlot, uint32 Count)
{
	const uint32 EndSlot = StartSlot + Count;

	UE_PLATFORM_HEAP_UPDATE_STATS(NumAllocatedSlots -= Count);

	while (StartSlot < EndSlot)
	{
		const uint32 PageIndex = SlotToPage(StartSlot);
		const uint32 PageEnd   = (PageIndex * SlotsPerPage) + SlotsPerPage;
		const uint32 Slice     = FMath::Min(PageEnd, EndSlot) - StartSlot;

		check(Pages[PageIndex].UsedSlots >= Slice);
		Pages[PageIndex].UsedSlots -= uint16(Slice);
		if (Pages[PageIndex].UsedSlots == 0)
		{
			// Page is now fully free but stays committed (cached) - it can be reclaimed by Trim later
			NumCachedFreePages.fetch_add(1, std::memory_order_relaxed);
		}
		StartSlot = PageEnd;
	}
}

void* FLargePageHeap::AllocSlots(uint32 NeedSlots, uint32 AlignSlots, bool bFromTop)
{
	AlignSlots = FMath::Max(AlignSlots, 1u);

	// An allocation that is an EXACT multiple of a 2MB page is forced to a page-aligned address
	const bool   bPageMultiple = (NeedSlots & (SlotsPerPage - 1)) == 0;
	AlignSlots = bPageMultiple ? FMath::Max(AlignSlots, SlotsPerPage) : AlignSlots;

	uint32 Pos = 0;
	FFreeArea* FreeArea = FindFit(NeedSlots, AlignSlots, Pos, bFromTop);
	if (UNLIKELY(!FreeArea))
	{
		return FreeArea;
	}

	return AllocateAt(FreeArea, Pos, NeedSlots);
}

void* FLargePageHeap::Malloc(SIZE_T Size, uint32 Alignment)
{
	Alignment = FMath::Max<uint32>(Alignment, 1);
	Size = UE::Memory::AlignSizeNoWrap(FMath::Max<SIZE_T>(Size, 1), AllocationGranularity);

	if ((Size == FSlotHeap::MinAllocSize || Size == FSlotHeap::MaxAllocSize) && Alignment <= FSlotHeap::MaxAllocSize)
	{
		if (void* Result = SlotHeap.Alloc(uint32(Size), Alignment))
		{
			return Result;
		}
	}

	// AllocInternal handles OOM internally
	return AllocInternal(Size, Alignment);
}

void* FLargePageHeap::AllocInternal(SIZE_T Size, uint32 Alignment)
{
	check(Alignment <= LargePageSize);

	const uint32 NeedSlots = UE::Memory::SizeToNumUnitsClamped(Size, AllocationGranularity);
	const uint32 AlignSlots = (Alignment + AllocationGranularity - 1) / AllocationGranularity;
	const bool bFromTop = ShouldAllocateTopDown(Size);

	void* Result = nullptr;
	LLM(int32 LLMDelta = 0);
	{
		UE::TUniqueLock Lock(Mutex);
		Result = AllocSlots(NeedSlots, AlignSlots, bFromTop);
		LLM(LLMDelta = PendingLLMDeltaPages);
		LLM(PendingLLMDeltaPages = 0);
	}
	LLM(UE::Memory::ReportPlatformHeapMemoryToLLM((int64)LLMDelta * LargePageSize));

	if (UNLIKELY(!Result))
	{
		FPlatformMemory::OnOutOfMemory(Size, Alignment);
	}

	FPlatformMemory::TrackPlatformHeapAlloc(Result, SIZE_T(NeedSlots) * AllocationGranularity);
	return Result;
}

void FLargePageHeap::Free(void* Ptr)
{
	if (SlotHeap.Contains(Ptr))
	{
		SlotHeap.Free(Ptr);
		return;
	}
	FreeInternal(Ptr);
}

void FLargePageHeap::FreeInternal(void* Ptr)
{
	// Fatal in every build: a foreign or double-freed pointer would otherwise write boundary tags and tree nodes at a computed slot and corrupt the heap.
	const bool bOwned = (const uint8*)Ptr >= Base && (const uint8*)Ptr < Base + LargePageHeapReservationSize && IsAligned(Ptr, AllocationGranularity);
	UE_CLOGF(!bOwned, LogMemory, Fatal, "FLargePageHeap asked to free %p, which is not in its reservation", Ptr);

	uint32 Slot = PtrToSlot(Ptr);
	const uint32 PageIndex = SlotToPage(Slot);

	// Before the lock: once the block is free, another thread can get the same address and report it
	FPlatformMemory::TrackPlatformHeapFree(Ptr);

	UE::TDynamicUniqueLock Lock(Mutex);

	UE_CLOGF(Pages[PageIndex].State != EPageState::Committed || !IsSlotAllocated(Slot), LogMemory, Fatal, "FLargePageHeap asked to free %p, which is not an allocated block", Ptr);
	uint32 AllocationLen = GetSlotAllocationLen(Slot);

	OnSlotsFreed(Slot, AllocationLen);

	// Clear the allocated flag first, so a second free of Ptr fails the check above.
	WriteAreaTags(Slot, AllocationLen);

	CoalesceFreeRegion(Slot, AllocationLen);
	AddFreeArea(Slot, AllocationLen);

#if ENABLE_LOW_LEVEL_MEM_TRACKER
	// Report what Trim decommitted since the last report, with Mutex released
	const int32 LLMDelta = PendingLLMDeltaPages;
	PendingLLMDeltaPages = 0;
	Lock.Unlock();
	UE::Memory::ReportPlatformHeapMemoryToLLM((int64)LLMDelta * LargePageSize);
#endif
}

void* FLargePageHeap::Realloc(void* Ptr, SIZE_T NewSize, uint32 Alignment)
{
	if (!Ptr)
	{
		return Malloc(NewSize, Alignment);
	}
	if (NewSize == 0)
	{
		Free(Ptr);
		return nullptr;
	}

	Alignment = FMath::Max<uint32>(Alignment, 16);

	if (SlotHeap.Contains(Ptr))
	{
		// The slot heap resizes 32KB<->64KB itself (in place, or by moving to a fresh slot).
		// A null result means the block must leave the slot heap (NewSize or Alignment > 64KB, or no 64KB slot is available): relocate into the arena.
		// Running out of 32KB slots does not return here, it is a fatal OOM inside the slot heap.
		if (void* Result = SlotHeap.Realloc(Ptr, NewSize, Alignment))
		{
			return Result;
		}
		const SIZE_T OldSize = SlotHeap.GetAllocationSize(Ptr);
		void* Result = AllocInternal(NewSize, Alignment);
		if (LIKELY(Result))
		{
			FMemory::Memcpy(Result, Ptr, FMath::Min<SIZE_T>(NewSize, OldSize));
			SlotHeap.Free(Ptr);
		}
		else
		{
			FPlatformMemory::OnOutOfMemory(NewSize, Alignment);
		}
		return Result;
	}

	const SIZE_T OldSize = GetAllocationSizeInternal(Ptr);
	if (IsAligned(Ptr, Alignment))
	{
		if (NewSize <= OldSize)
		{
			ShrinkAllocation(Ptr, NewSize);
			TrackResizeInPlace(Ptr, OldSize, GetAllocationSizeInternal(Ptr));
			return Ptr;
		}
		if (TryGrowAllocationInplace(Ptr, NewSize))
		{
			TrackResizeInPlace(Ptr, OldSize, GetAllocationSizeInternal(Ptr));
			return Ptr;
		}
	}
	void* Result = Malloc(NewSize, Alignment);
	if (LIKELY(Result))
	{
		FMemory::Memcpy(Result, Ptr, FMath::Min<SIZE_T>(NewSize, OldSize));
		FreeInternal(Ptr);
	}
	else
	{
		FPlatformMemory::OnOutOfMemory(NewSize, Alignment);
	}
	return Result;
}

void FLargePageHeap::ShrinkAllocation(void* Ptr, SIZE_T NewSize)
{
	const uint32 Slot = PtrToSlot(Ptr);

	UE::TUniqueLock Lock(Mutex);

	check(IsSlotAllocated(Slot));
	const uint32 OldLen = GetSlotAllocationLen(Slot);
	const uint32 NewLen = uint32((NewSize + AllocationGranularity - 1) / AllocationGranularity);

	// NewSize can round to the same amount of slots as current allocation, so we need to exit early
	// TODO: move out to Realloc?!
	if (NewLen >= OldLen)
	{
		return;
	}

	MarkSlotAllocated(Slot, NewLen);

	uint32 TailStart = Slot + NewLen;
	uint32 TailLen = OldLen - NewLen;

	OnSlotsFreed(TailStart, TailLen);
	//TODO: explicitly coalesce to the right only?!
	CoalesceFreeRegion(TailStart, TailLen);
	AddFreeArea(TailStart, TailLen);
}

bool FLargePageHeap::TryGrowAllocationInplace(void* Ptr, SIZE_T NewSize)
{
	const uint32 Slot = PtrToSlot(Ptr);

	UE::TDynamicUniqueLock Lock(Mutex);

	check(IsSlotAllocated(Slot));
	const uint32 OldLen = GetSlotAllocationLen(Slot);
	const uint32 NewLen = UE::Memory::SizeToNumUnitsClamped(NewSize, AllocationGranularity);

	const uint32 Extra = NewLen - OldLen;
	const uint32 RightNeighbourAreaStart = Slot + OldLen;   // first slot past the allocation
	if (RightNeighbourAreaStart >= NumSlots)
	{
		return false;
	}

	if (IsSlotAllocated(RightNeighbourAreaStart))
	{
		return false;
	}
	const uint32 RightLen = GetSlotAllocationLen(RightNeighbourAreaStart);
	if (RightLen < Extra)
	{
		return false;
	}

	RemoveFreeArea(GetFreeArea(RightNeighbourAreaStart));
	MarkSlotAllocated(Slot, NewLen);

	OnSlotsAllocated(RightNeighbourAreaStart, Extra);
	if (RightLen > Extra)
	{
		AddFreeArea(RightNeighbourAreaStart + Extra, RightLen - Extra);
	}

#if ENABLE_LOW_LEVEL_MEM_TRACKER
	const int32 LLMDelta = PendingLLMDeltaPages;
	PendingLLMDeltaPages = 0;
	Lock.Unlock();
	UE::Memory::ReportPlatformHeapMemoryToLLM((int64)LLMDelta * LargePageSize);
#endif

	return true;
}

SIZE_T FLargePageHeap::GetAllocationSize(const void* Ptr) const
{
	if (SlotHeap.Contains(Ptr))
	{
		return SlotHeap.GetAllocationSize(Ptr);
	}

	if ((const uint8*)Ptr >= Base && (const uint8*)Ptr < Base + LargePageHeapReservationSize)
	{
		return GetAllocationSizeInternal(Ptr);
	}

	return 0;
}

SIZE_T FLargePageHeap::GetAllocationSizeInternal(const void* Ptr) const
{
	const uint32 Slot = PtrToSlot(Ptr);
	return SIZE_T(GetSlotAllocationLen(Slot)) * AllocationGranularity;
}

void FLargePageHeap::Trim()
{
	// Never calls into LLM: a commit that fails inside an LLM allocation trims this heap, and LLM can hold its own locks there.
	// The decommitted bytes go to PendingLLMDeltaPages, which the next allocation or free reports with Mutex released.
	{
		UE::TUniqueLock Lock(Mutex);

		// Trim is rare, so a flat scan of the entire page array is fine (2KB for 4GB reservation). It makes trimming itself, when LPH is committing memory a lot easier.
		uint32 Page = 1;	// Page 0 is always occupied by metadata, so we start from 1

		//TODO: store high watermark to reduce scan range?
		while (Page < NumPages)
		{
			// Skip pages that are committed right now if this Trim is called during commit
			if (Pages[Page].State != EPageState::Committed || Pages[Page].UsedSlots != 0 || (Page >= CurrentAllocFirstPage && Page < CurrentAllocPastPage))
			{
				++Page;
				continue;
			}

			// Check if FFreeArea is stored in-place exactly at the beginning of the free page that is about to be decommitted.
			// If it is - it needs to be moved into NodeBackupPool[Page] and other nodes that point to it need to update their pointers - O(1) operation
			if (Pages[Page].FreeAreaStartsHere)
			{
				const uint32 StartSlot = Page * SlotsPerPage;
				FreeAreas.RelocateNode(GetFreeArea(StartSlot), &NodeBackupPool[Page]);
			}

			// Scan how many consecutive pages we can decommit in one syscall
			uint32 RunEnd = Page;
			Pages[Page].State = EPageState::Decommitted;
			while (RunEnd + 1 < NumPages && Pages[RunEnd + 1].State == EPageState::Committed && Pages[RunEnd + 1].UsedSlots == 0
				&& !(RunEnd + 1 >= CurrentAllocFirstPage && RunEnd + 1 < CurrentAllocPastPage))
			{
				++RunEnd;
				Pages[RunEnd].State = EPageState::Decommitted;
			}

			const uint32 Count = RunEnd - Page + 1;
			const SSIZE_T Size = SIZE_T(Count) * LargePageSize;
			MemoryBlock.DecommitByPtr(Base + uint64(Page) * LargePageSize, Size);

			NumCachedFreePages.fetch_sub(Count, std::memory_order_relaxed);
			LLM(PendingLLMDeltaPages -= Count);
			UE_PLATFORM_HEAP_UPDATE_STATS(NumCommittedPages -= Count);

			Page = RunEnd + 1;
		}
	}

	SlotHeap.Trim();
}

uint64 FLargePageHeap::GetCachedFreeBytes() const
{
	return uint64(NumCachedFreePages.load(std::memory_order_relaxed)) * LargePageSize + SlotHeap.GetCachedFreeBytes();
}

void FLargePageHeap::GetMemStats(FPlatformHeapMemStats& Out) const
{
#if UE_PLATFORM_HEAP_STATS
	{
		UE::TUniqueLock Lock(Mutex);
		Out.HeapCommitted = uint64(NumCommittedPages) * LargePageSize;
		Out.HeapAllocated = uint64(NumAllocatedSlots) * AllocationGranularity;
		Out.HeapCached    = uint64(NumCachedFreePages.load(std::memory_order_relaxed)) * LargePageSize;
		Out.NumFreeAreas  = FreeAreas.GetNumItems();
	}

	SlotHeap.GetMemStats(Out.SlotCommitted, Out.SlotAllocated, Out.SlotCached);
#endif
}

#if UE_PLATFORM_HEAP_VALIDATION
void FLargePageHeap::Validate() const
{
	SlotHeap.Validate();

	UE::TUniqueLock Lock(Mutex);

	checkf(CurrentAllocFirstPage == 0 && CurrentAllocPastPage == 0, TEXT("FLargePageHeap: allocation fence [%u, %u) is still set"), CurrentAllocFirstPage, CurrentAllocPastPage);

	FreeAreas.Validate();

	// Each tree node must describe a free area that the tags agree with, and sit where GetFreeArea finds it.
	// With the node count matched against the tag walk below, this makes tree nodes and free areas one-to-one.
	for (FFreeArea* Area = FreeAreas.First(); Area; Area = Area->Next())
	{
		checkf(Area->Len > 0 && Area->StartSlot < NumSlots && Area->Len <= NumSlots - Area->StartSlot, TEXT("FLargePageHeap: free area node [%u, +%u) is out of range"), Area->StartSlot, Area->Len);
		checkf(!IsSlotAllocated(Area->StartSlot) && GetSlotAllocationLen(Area->StartSlot) == Area->Len, TEXT("FLargePageHeap: tags at slot %u disagree with free area node of %u slots"), Area->StartSlot, Area->Len);
		checkf(GetFreeArea(Area->StartSlot) == Area, TEXT("FLargePageHeap: free area node for slot %u is not where GetFreeArea looks for it"), Area->StartSlot);
	}

	uint32 NumFreeAreas = 0;
	uint32 NumAllocated = 0;
	uint32 NumCommitted = 0;
	uint32 NumCached = 0;
	bool   bPrevAreaFree = false;

	// Per-page totals accumulate while the walk is inside Page, and are checked once the walk moves past it
	uint32 Page = 0;
	uint32 PageUsedSlots = 0;
	bool   bFreeAreaStartsAtPage = false;

	auto FinishPagesBelow = [this, &Page, &PageUsedSlots, &bFreeAreaStartsAtPage, &NumCommitted, &NumCached](uint32 EndPage)
	{
		for (; Page < EndPage; ++Page)
		{
			const FPage& PageInfo = Pages[Page];
			checkf(PageInfo.UsedSlots == PageUsedSlots, TEXT("FLargePageHeap: page %u UsedSlots is %u, tags hold %u"), Page, uint32(PageInfo.UsedSlots), PageUsedSlots);
			checkf(PageInfo.FreeAreaStartsHere == uint16(bFreeAreaStartsAtPage), TEXT("FLargePageHeap: page %u FreeAreaStartsHere is %u, expected %u"), Page, uint32(PageInfo.FreeAreaStartsHere), uint32(bFreeAreaStartsAtPage));
			if (PageInfo.State == EPageState::Committed)
			{
				++NumCommitted;
				NumCached += (PageInfo.UsedSlots == 0) ? 1 : 0;
			}
			PageUsedSlots = 0;
			bFreeAreaStartsAtPage = false;
		}
	};

	uint32 Slot = 0;
	while (Slot < NumSlots)
	{
		const uint8  Tag = SlotAllocatedLen[Slot];
		const uint32 Len = GetSlotAllocationLen(Slot);
		checkf(Len > 0 && Len <= NumSlots - Slot, TEXT("FLargePageHeap: area at slot %u has invalid length %u"), Slot, Len);
		checkf(((Tag & SlotWideFlag) != 0) == (Len > SlotMaxNarrowLen), TEXT("FLargePageHeap: area at slot %u of %u slots has the wrong tag encoding"), Slot, Len);

		const uint32 EndSlot = Slot + Len - 1;
		checkf(SlotAllocatedLen[EndSlot] == Tag && GetSlotAllocationLenAtEnd(EndSlot) == Len, TEXT("FLargePageHeap: area at slot %u has mismatched end tag at slot %u"), Slot, EndSlot);

		const uint32 FirstPage = SlotToPage(Slot);
		const uint32 LastPage  = SlotToPage(EndSlot);
		FinishPagesBelow(FirstPage);

		if (Tag & SlotAllocFlag)
		{
			for (uint32 AreaPage = FirstPage; AreaPage <= LastPage; ++AreaPage)
			{
				FinishPagesBelow(AreaPage);
				checkf(Pages[AreaPage].State == EPageState::Committed, TEXT("FLargePageHeap: allocation at slot %u spans decommitted page %u"), Slot, AreaPage);
				PageUsedSlots += FMath::Min(EndSlot + 1, (AreaPage + 1) * SlotsPerPage) - FMath::Max(Slot, AreaPage * SlotsPerPage);
			}
			NumAllocated += Len;
			bPrevAreaFree = false;
		}
		else
		{
			checkf(!bPrevAreaFree, TEXT("FLargePageHeap: free area at slot %u was not coalesced with its left neighbour"), Slot);
			checkf(Pages[FirstPage].State == EPageState::Committed || IsAligned(Slot, SlotsPerPage), TEXT("FLargePageHeap: free area at slot %u starts mid-way into decommitted page %u"), Slot, FirstPage);

			const FFreeArea* Area = GetFreeArea(Slot);
			checkf(Area->StartSlot == Slot && Area->Len == Len, TEXT("FLargePageHeap: free area node for slot %u holds [%u, +%u), tags say %u slots"), Slot, Area->StartSlot, Area->Len, Len);

			// Several free areas can start in one page, only the one at its first slot sets the flag
			bFreeAreaStartsAtPage |= IsAligned(Slot, SlotsPerPage);
			++NumFreeAreas;
			bPrevAreaFree = true;
		}

		Slot += Len;
	}
	FinishPagesBelow(NumPages);

	checkf(NumFreeAreas == FreeAreas.GetNumItems(), TEXT("FLargePageHeap: tags hold %u free areas, tree holds %u"), NumFreeAreas, FreeAreas.GetNumItems());
	checkf(NumCachedFreePages.load(std::memory_order_relaxed) == NumCached, TEXT("FLargePageHeap: NumCachedFreePages is %u, pages hold %u"), NumCachedFreePages.load(std::memory_order_relaxed), NumCached);

#if UE_PLATFORM_HEAP_STATS
	checkf(NumCommittedPages == NumCommitted, TEXT("FLargePageHeap: NumCommittedPages is %u, pages hold %u"), NumCommittedPages, NumCommitted);
	checkf(NumAllocatedSlots == NumAllocated, TEXT("FLargePageHeap: NumAllocatedSlots is %u, tags hold %u"), NumAllocatedSlots, NumAllocated);
#endif
}
#endif	//~UE_PLATFORM_HEAP_VALIDATION

FORCEINLINE uint32 FLargePageHeap::PtrToSlot(const void* Ptr) const
{
	return uint32(uint64((const uint8*)Ptr - Base) / AllocationGranularity);
}

FORCEINLINE uint32 FLargePageHeap::SlotToPage(uint32 Slot) const
{
	return Slot / SlotsPerPage;
}

FORCEINLINE uint8* FLargePageHeap::SlotToPtr(uint32 Slot) const
{
	return Base + uint64(Slot) * AllocationGranularity;
}

// A wide (>= 64 slot) length is stored in the tag table's interior bytes, at an address that is not aligned for uint32.
// Memcpy of a constant 4 bytes compiles to one unaligned load or store and is a defined behavior
static FORCEINLINE void StoreWideLen(uint8* At, uint32 Len)
{
	FMemory::Memcpy(At, &Len, sizeof(Len));
}

static FORCEINLINE uint32 LoadWideLen(const uint8* At)
{
	uint32 Len;
	FMemory::Memcpy(&Len, At, sizeof(Len));
	return Len;
}

FORCEINLINE bool FLargePageHeap::IsSlotAllocated(uint32 Slot) const
{
	return (SlotAllocatedLen[Slot] & SlotAllocFlag) != 0;
}

FORCEINLINE void FLargePageHeap::WriteAreaTags(uint32 StartSlot, uint32 Len, uint8 AllocTag)
{
	const uint32 EndSlot = StartSlot + Len - 1;

	if (Len <= SlotMaxNarrowLen)
	{
		const uint8 Tag = AllocTag | uint8(Len);
		SlotAllocatedLen[StartSlot] = Tag;
		SlotAllocatedLen[EndSlot]   = Tag;   // StartSlot == EndSlot for a 1-slot area
		return;
	}

	// For large alloc write tags on both ends, followed\preceded by 32-bit length
	const uint8 Tag = AllocTag | SlotWideFlag;
	SlotAllocatedLen[StartSlot] = Tag;
	SlotAllocatedLen[EndSlot]   = Tag;
	StoreWideLen(&SlotAllocatedLen[StartSlot + 1], Len);
	StoreWideLen(&SlotAllocatedLen[EndSlot - 4],   Len);
}

FORCEINLINE void FLargePageHeap::MarkSlotAllocated(uint32 StartSlot, uint32 Len)
{
	WriteAreaTags(StartSlot, Len, SlotAllocFlag);
}

FORCEINLINE uint32 FLargePageHeap::GetSlotAllocationLen(uint32 StartSlot) const
{
	const uint8 Tag = SlotAllocatedLen[StartSlot];
	return (Tag & SlotWideFlag) ? LoadWideLen(&SlotAllocatedLen[StartSlot + 1]) : uint32(Tag & SlotLenMask);
}

FORCEINLINE uint32 FLargePageHeap::GetSlotAllocationLenAtEnd(uint32 EndSlot) const
{
	const uint8 Tag = SlotAllocatedLen[EndSlot];
	return (Tag & SlotWideFlag) ? LoadWideLen(&SlotAllocatedLen[EndSlot - 4]) : uint32(Tag & SlotLenMask);
}
