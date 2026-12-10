// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/SimplePageHeap.h"
#include "HAL/SlotHeap.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Async/UniqueLock.h"
#include "CoreGlobals.h"
#include "Logging/LogMacros.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformProperties.h"

using FVirtualMemoryBlock = FPlatformMemory::FPlatformVirtualMemoryBlock;

// Metadata is allocated in 2mb pages to improve TLB perf.
// At 8 bytes per record it is 262144 records, so a chunk covers 1GB of address space at a 4KB granularity.
// Records per chunk must stay a power of two, the record table masks off the low bits of the address to index them.
static constexpr SIZE_T SimplePageHeapMetaChunkBytes = FSlotHeap::LargePageSize;


namespace UE
{
	namespace Private
	{
		// Linear allocator that uses 2mb pages
		class FMetaDataAllocator
		{
		public:
			void* Alloc(SIZE_T Size)
			{
				uint8* Result = Align(Cursor, 16);
				uint8* NewCursor = Result + Size;
				if (NewCursor > Base + FSimplePageHeap::MetaDataReserveBytes)
				{
					return nullptr;
				}

				CommitUpTo(NewCursor);

				Cursor = NewCursor;
				return Result;
			}

			// Commits the memory of the next allocations, Size bytes in at most two of them, so that Alloc only moves the cursor.
			// The caller must keep every other thread out of Alloc from this call until its own allocations are done.
			void EnsureCommitted(SIZE_T Size)
			{
				// One more alignment gap for the second allocation
				uint8* End = Align(Cursor, 16) + Size + 16;
				CommitUpTo(FMath::Min(End, Base + FSimplePageHeap::MetaDataReserveBytes));
			}

			// Use a range the owner already reserved, instead of reserving one on first Alloc
			void InitReservation(void* InReservation)
			{
				check(!Base && IsAligned(InReservation, FSlotHeap::LargePageSize));
				Base = (uint8*)InReservation;
				VMPages = uint32(FSimplePageHeap::MetaDataReserveBytes / FVirtualMemoryBlock::GetVirtualSizeAlignment());
				Cursor = Base;
			}

#if ENABLE_LOW_LEVEL_MEM_TRACKER
			// The commits run under the owner's locks, and LLM can allocate under its own locks, so the owner reports the commits once it released them
			int64 TakePendingLLMBytes()
			{
				const int64 Result = PendingLLMBytes;
				PendingLLMBytes = 0;
				return Result;
			}

		private:
			int64  PendingLLMBytes = 0;	// committed but not reported to LLM yet
#endif
		private:
			void CommitUpTo(uint8* End)
			{
				if (End > Base + CommittedBytes)
				{
					const SIZE_T CommitBytes = Align(SIZE_T(End - (Base + CommittedBytes)), FSlotHeap::LargePageSize);
					FVirtualMemoryBlock(Base, VMPages).CommitByPtr(Base + CommittedBytes, CommitBytes);
					CommittedBytes += CommitBytes;
					LLM(PendingLLMBytes += CommitBytes);
				}
			}

			// Plain members only: FVirtualMemoryBlock has no constexpr constructor, so it is rebuilt from Base and VMPages on use
			uint8* Base = nullptr;
			uint8* Cursor = nullptr;
			uint64 CommittedBytes = 0;
			uint32 VMPages = 0;
		};

		// This code can be executed before dynamic initializers run, so this must be initialized at compile time
		static constinit FMetaDataAllocator GMetaDataAllocator;

	}	// Private
}	// UE

static void* AllocateMetaDataMemory(SIZE_T Size)
{
	return UE::Private::GMetaDataAllocator.Alloc(Size);
}

FSimplePageHeap::FSimplePageHeap(void* InReservation)
	: SlotHeap(InReservation)
{
	UE::Private::GMetaDataAllocator.InitReservation((uint8*)InReservation + FSlotHeap::PlatformSlotHeapReservationSize);

	const uint64 SlotMetaBytes = FSlotHeap::GetMetaDataSize();
	void* SlotMeta = AllocateMetaDataMemory(SlotMetaBytes);
	checkf(SlotMeta, TEXT("FSimplePageHeap failed to reserve %" UINT64_FMT " slot heap metadata bytes"), SlotMetaBytes);
	SlotHeap.InitMetadata(SlotMeta, SlotMetaBytes);

	const FPlatformMemoryConstants& Constants = FPlatformMemory::GetConstants();
	PageSize = (uint32)Constants.PageSize;
	checkf(Constants.AddressLimit > Constants.AddressStart, TEXT("FSimplePageHeap needs the platform's virtual address range to place its book keeping table"));
	PageAllocs.Init(PageSize, Constants.AddressStart, Constants.AddressLimit, SimplePageHeapMetaChunkBytes, &AllocateMetaDataMemory);

	LLM(UE::Memory::ReportPlatformHeapMemoryToLLM(UE::Private::GMetaDataAllocator.TakePendingLLMBytes()));
}

bool FSimplePageHeap::Contains(const void* Ptr) const
{
	if (SlotHeap.Contains(Ptr))
	{
		return true;
	}

	UE::TUniqueLock Lock(Mutex);
	const FPageAlloc* Record = PageAllocs.Find(Ptr);
	return Record && Record->CommitPages != 0;
}

uint64 FSimplePageHeap::GetSlotHeapBaseAddress() const
{
	return SlotHeap.GetBaseAddress();
}

void* FSimplePageHeap::Malloc(SIZE_T Size, uint32 Alignment)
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

	return AllocPages(Size, Alignment);
}

void* FSimplePageHeap::AllocPages(SIZE_T Size, uint32 Alignment)
{
	checkf(FMath::IsPowerOfTwo(Alignment), TEXT("FSimplePageHeap needs a power of two alignment, got %u"), Alignment);

	const int MaxPlatformAlignment = FPlatformProperties::GetMaxSupportedVirtualMemoryAlignment();
	checkf(Alignment <= MaxPlatformAlignment, TEXT("FSimplePageHeap cannot align an allocation to %u bytes, the platform reserves at most %u"), Alignment, MaxPlatformAlignment);

	const SIZE_T CommitBytes = UE::Memory::AlignSizeNoWrap(Size, PageSize);

	FVirtualMemoryBlock Block = FVirtualMemoryBlock::AllocateVirtual(CommitBytes, Alignment);
	void* Ptr = Block.GetVirtualPointer();
	if (UNLIKELY(!Ptr))
	{
		FPlatformMemory::OnOutOfMemory(Size, Alignment);
	}

	Block.Commit(0, CommitBytes);
	UE::Memory::ReportPlatformHeapMemoryToLLM(int64(CommitBytes));

	const uint32 VMPages = Block.GetActualSizeInPages();
	auto RegisterPageAlloc = [this, Ptr, CommitBytes, VMPages](FPageAlloc* Record)
	{
		checkf(Record->CommitPages == 0, TEXT("FSimplePageHeap handed out %p twice"), Ptr);
		Record->CommitPages = uint32(CommitBytes / PageSize);
		Record->VMPages = VMPages;

		UE_PLATFORM_HEAP_UPDATE_STATS(NumCommittedPageBytes += CommitBytes);
		UE_PLATFORM_HEAP_UPDATE_STATS(++NumPageAllocs);
	};

	{
		UE::TUniqueLock Lock(Mutex);
		if (FPageAlloc* Record = PageAllocs.Find(Ptr))
		{
			RegisterPageAlloc(Record);
			return Ptr;
		}
	}

	// No record chunk covers Ptr yet, and a new chunk needs a 2MB commit. Under Mutex that syscall would stall every thread that frees or queries a page allocation.
	// MetaDataMutex leaves this thread as the only one that takes metadata memory, so it commits with Mutex released, and FindOrCreate then only moves the cursor.
	LLM(int64 MetaDataLLMBytes = 0);
	{
		UE::TUniqueLock MetaDataLock(MetaDataMutex);
		UE::TDynamicUniqueLock Lock(Mutex);

		// Threads that need the same chunk queue on MetaDataMutex, so an earlier one can have created it
		if (!PageAllocs.Find(Ptr))
		{
			Lock.Unlock();
			UE::Private::GMetaDataAllocator.EnsureCommitted(PageAllocs.GetMaxMetaDataSizePerCreate());
			Lock.Lock();
		}

		RegisterPageAlloc(PageAllocs.FindOrCreate(Ptr));
		LLM(MetaDataLLMBytes = UE::Private::GMetaDataAllocator.TakePendingLLMBytes());
	}
	LLM(UE::Memory::ReportPlatformHeapMemoryToLLM(MetaDataLLMBytes));

	return Ptr;
}

void FSimplePageHeap::Free(void* Ptr)
{
	if (SlotHeap.Contains(Ptr))
	{
		SlotHeap.Free(Ptr);
		return;
	}

	const bool bFreed = FreePages(Ptr);
	UE_CLOGF(!bFreed, LogMemory, Fatal, "FSimplePageHeap asked to free %p, which it did not allocate", Ptr);
}

bool FSimplePageHeap::FreePages(void* Ptr)
{
	SIZE_T CommitBytes = 0;
	uint32 VMPages = 0;

	{
		UE::TUniqueLock Lock(Mutex);

		FPageAlloc* Record = PageAllocs.Find(Ptr);
		if (!Record || Record->CommitPages == 0)
		{
			return false;
		}

		CommitBytes = SIZE_T(Record->CommitPages) * PageSize;
		VMPages = Record->VMPages;

		// Clear the record
		Record->CommitPages = 0;

		UE_PLATFORM_HEAP_UPDATE_STATS(NumCommittedPageBytes -= CommitBytes);
		UE_PLATFORM_HEAP_UPDATE_STATS(--NumPageAllocs);
	}

	FVirtualMemoryBlock Block(Ptr, VMPages);
	Block.Decommit(0, CommitBytes);
	UE::Memory::ReportPlatformHeapMemoryToLLM(-int64(CommitBytes));
	Block.FreeVirtual();

	return true;
}

void* FSimplePageHeap::Realloc(void* Ptr, SIZE_T NewSize, uint32 Alignment)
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
		if (void* Result = SlotHeap.Realloc(Ptr, NewSize, Alignment))
		{
			return Result;
		}

		// Outgrew both slot classes or needs more than 64KB alignment, so it has to move to the page path
		const SIZE_T OldSize = SlotHeap.GetAllocationSize(Ptr);
		void* Result = AllocPages(NewSize, Alignment);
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

	const SIZE_T OldSize = GetAllocationSize(Ptr);
	checkf(OldSize, TEXT("FSimplePageHeap asked to realloc %p, which it did not allocate"), Ptr);

	const bool bAligned = IsAligned(Ptr, Alignment);
	const SIZE_T NewCommitBytes = UE::Memory::AlignSizeNoWrap(NewSize, PageSize);
	if (bAligned && NewCommitBytes == OldSize)
	{
		return Ptr;
	}

	if (bAligned && NewCommitBytes < OldSize)
	{
		// Shrink in place by giving the tail pages back. The reservation is untouched, so VMPages still describes the block Free releases.
		const SIZE_T TailBytes = OldSize - NewCommitBytes;
		{
			UE::TUniqueLock Lock(Mutex);

			FPageAlloc* Record = PageAllocs.Find(Ptr);
			check(Record && Record->CommitPages != 0);

			FVirtualMemoryBlock Block(Ptr, Record->VMPages);
			Block.DecommitByPtr((uint8*)Ptr + NewCommitBytes, TailBytes);

			Record->CommitPages = uint32(NewCommitBytes / PageSize);

			UE_PLATFORM_HEAP_UPDATE_STATS(NumCommittedPageBytes -= TailBytes);
		}

		// LLM can allocate under its own locks, and an LLM allocation that fails to commit trims the platform heap, so report with the mutex released
		UE::Memory::ReportPlatformHeapMemoryToLLM(-int64(TailBytes));

		return Ptr;
	}

	//TODO: try to extend allocation in place

	// Growing, or realigning, means a new reservation. Route it through Malloc so a request that now fits a slot class lands in the slot heap.
	void* NewPtr = Malloc(NewSize, Alignment);
	if (!NewPtr)
	{
		return nullptr;
	}
	FMemory::Memcpy(NewPtr, Ptr, FMath::Min<SIZE_T>(NewSize, OldSize));
	FreePages(Ptr);

	return NewPtr;
}

SIZE_T FSimplePageHeap::GetAllocationSize(const void* Ptr) const
{
	if (SlotHeap.Contains(Ptr))
	{
		return SlotHeap.GetAllocationSize(Ptr);
	}

	UE::TUniqueLock Lock(Mutex);
	const FPageAlloc* Record = PageAllocs.Find(Ptr);
	return Record ? (SIZE_T(Record->CommitPages) * PageSize) : 0;
}

void FSimplePageHeap::Trim()
{
	SlotHeap.Trim();
}

uint64 FSimplePageHeap::GetCachedFreeBytes() const
{
	return SlotHeap.GetCachedFreeBytes();
}

void FSimplePageHeap::GetMemStats(FPlatformHeapMemStats& Out) const
{
#if UE_PLATFORM_HEAP_STATS
	{
		UE::TUniqueLock Lock(Mutex);

		// Every page path allocation is committed to its rounded size and nothing is retained, so allocated and committed agree
		Out.HeapCommitted = NumCommittedPageBytes;
		Out.HeapAllocated = NumCommittedPageBytes;
		Out.HeapCached    = 0;
		Out.NumFreeAreas  = 0;
	}

	SlotHeap.GetMemStats(Out.SlotCommitted, Out.SlotAllocated, Out.SlotCached);
#endif
}

#if UE_PLATFORM_HEAP_VALIDATION
void FSimplePageHeap::Validate() const
{
	SlotHeap.Validate();

	UE::TUniqueLock Lock(Mutex);

	PageAllocs.Validate();

	const uint64 VMPageBytes = FVirtualMemoryBlock::GetVirtualSizeAlignment();
	uint32 NumAllocs = 0;
	uint64 CommittedBytes = 0;

	PageAllocs.ForEachRecord([this, VMPageBytes, &NumAllocs, &CommittedBytes](const void* Ptr, const FPageAlloc& Record)
	{
		// FreePages clears CommitPages only, so a freed record can keep a stale VMPages
		if (Record.CommitPages == 0)
		{
			return;
		}

		const uint64 CommitBytes   = uint64(Record.CommitPages) * PageSize;
		const uint64 ReservedBytes = uint64(Record.VMPages) * VMPageBytes;
		checkf(!SlotHeap.Contains(Ptr), TEXT("FSimplePageHeap: page allocation %p is inside the slot heap"), Ptr);
		checkf(ReservedBytes >= CommitBytes, TEXT("FSimplePageHeap: page allocation %p commits %" UINT64_FMT " bytes of a %" UINT64_FMT " byte reservation"), Ptr, CommitBytes, ReservedBytes);

		// Records are keyed by base address, so a live record inside this reservation means two allocations overlap
		for (uint64 Offset = PageSize; Offset < ReservedBytes; Offset += PageSize)
		{
			const FPageAlloc* Inner = PageAllocs.Find((const uint8*)Ptr + Offset);
			checkf(!Inner || Inner->CommitPages == 0, TEXT("FSimplePageHeap: page allocation %p overlaps the one at %p"), (const uint8*)Ptr + Offset, Ptr);
		}

		++NumAllocs;
		CommittedBytes += CommitBytes;
	});

#if UE_PLATFORM_HEAP_STATS
	checkf(NumPageAllocs == NumAllocs, TEXT("FSimplePageHeap: NumPageAllocs is %u, records hold %u"), NumPageAllocs, NumAllocs);
	checkf(NumCommittedPageBytes == CommittedBytes, TEXT("FSimplePageHeap: NumCommittedPageBytes is %" UINT64_FMT ", records hold %" UINT64_FMT), NumCommittedPageBytes, CommittedBytes);
#endif	
}
#endif	//~UE_PLATFORM_HEAP_VALIDATION
