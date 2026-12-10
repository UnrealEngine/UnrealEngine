// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/MallocStomp2.h"

#if WITH_MALLOC_STOMP2
#include "Math/UnrealMathUtility.h"
#include "Misc/Parse.h"
#include "HAL/UnrealMemory.h"
#include "HAL/IConsoleManager.h"
#include "GenericPlatform/GenericPlatformMemory.h"
#include "Algo/BinarySearch.h"
#include "Templates/AlignmentTemplates.h"
#include "CoreGlobals.h"
#include "Logging/LogMacros.h"
#include "Containers/Ticker.h"
#include "Templates/Function.h"

#if PLATFORM_MICROSOFT
#include "Microsoft/WindowsHWrapper.h"
#endif

CORE_API FMallocStomp2* GMallocStomp2 = nullptr;
CORE_API bool GMallocStomp2Enabled = false;

// Distinct from GMallocStomp2Enabled (which controls whether MallocStomp2 is instantiated as the allocator): this gates whether it actually traps allocations, so it can be turned on at runtime mid-session via the MallocStomp2.RuntimeEnabled CVar.
static int32 GMallocStomp2RuntimeEnabled = 1;
static FAutoConsoleVariableRef CVarMallocStomp2RuntimeEnabled(
	TEXT("MallocStomp2.RuntimeEnabled"),
	GMallocStomp2RuntimeEnabled,
	TEXT("Runtime toggle for MallocStomp2 trapping. When 0, MallocStomp2 stays instantiated but forwards allocations to the underlying allocator."),
	ECVF_Default);

static std::atomic<int64> GMallocStomp2CommittedBytes = 0;

static int32 GMallocStomp2CommitLimitMB = 0;
static FAutoConsoleVariableRef CVarMallocStomp2CommitLimitMB(
	TEXT("MallocStomp2.CommitLimitMB"),
	GMallocStomp2CommitLimitMB,
	TEXT("Maximum total megabytes MallocStomp2 may have committed at once. 0 = unlimited.\n")
	TEXT("When the limit is reached, allocations fall back to the underlying allocator."),
	ECVF_Default);

static bool TryReserveCommitQuota(SIZE_T Bytes)
{
	const int64 NewTotal = GMallocStomp2CommittedBytes.fetch_add(int64(Bytes), std::memory_order_relaxed) + int64(Bytes);
	const int64 LimitMB = int64(GMallocStomp2CommitLimitMB);
	if (LimitMB > 0 && NewTotal > LimitMB * 1024 * 1024)
	{
		GMallocStomp2CommittedBytes.fetch_sub(int64(Bytes), std::memory_order_relaxed);
		return false;
	}
	return true;
}

static void ReleaseCommitQuota(SIZE_T Bytes)
{
	// Clamp at zero via CAS: a double free on a path without a decommit guard (multi-block) must not drive the counter
	// negative and silently hand back quota that was never reserved.
	int64 Current = GMallocStomp2CommittedBytes.load(std::memory_order_relaxed);
	int64 Desired;
	do
	{
		Desired = (Current > int64(Bytes)) ? (Current - int64(Bytes)) : 0;
	} while (!GMallocStomp2CommittedBytes.compare_exchange_weak(Current, Desired, std::memory_order_relaxed));
}


uint32 FMallocStomp2::DisableTlsSlot = FPlatformTLS::InvalidTlsSlot;
SIZE_T FMallocStomp2::MinSize = 0;
SIZE_T FMallocStomp2::MaxSize = 0;

FMallocStomp2::FMallocStomp2(FMalloc* InMalloc, const bool InUseOverrunMode)
	: PageSize(FPlatformMemory::GetConstants().PageSize)
	, UsedMalloc(InMalloc)
	, bUseOverrunMode(InUseOverrunMode)
{
}

uint64 FMallocStomp2::ComputeMaxFootprint() const
{
	// Overrun records nothing (the size is recovered from the slot geometry on free); underrun parks the requested
	// size in a trailing uint64.
	return LIKELY(bUseOverrunMode)
		? Align(MaxSize, PageSize)
		: Align(MaxSize + sizeof(uint64), PageSize);
}

// Allocations the trap hands straight to the underlying allocator.
static bool ShouldPassThrough(SIZE_T Size, uint32 Alignment, SIZE_T PageSize)
{
	return !GMallocStomp2RuntimeEnabled || Size < FMallocStomp2::MinSize || Size >= FMallocStomp2::MaxSize || Alignment > PageSize || FPlatformTLS::GetTlsValue(FMallocStomp2::DisableTlsSlot) != 0;
}

void* FMallocStomp2::Malloc(SIZE_T Size, uint32 Alignment)
{
	void* Result = TryMalloc(Size, Alignment);

	if (Result == nullptr)
	{
		FPlatformMemory::OnOutOfMemory(Size, Alignment);
	}

	return Result;
}

void* FMallocStomp2::TryMalloc(SIZE_T Size, uint32 Alignment)
{
	// 64-bit ABIs on x86_64 expect a 16-byte alignment
	Alignment = FMath::Max<uint32>(Alignment, 16U);

	if (ShouldPassThrough(Size, Alignment, PageSize))
	{
		return UsedMalloc->Malloc(Size, Alignment);
	}

	const uint64 AlignedSize = Align(Size, Alignment);

	// Every tracked allocation occupies one fixed-size slot: the max footprint + a guard page. Both modes commit the
	// whole footprint, so the guard sits at a constant offset from the slot base and Free recovers the slot from the
	// payload pointer alone - no per-allocation header. The constant stride also tiles the ring into a non-overlapping
	// grid, so after a wrap a slot is claimed by winning just its first page.
	const uint64 MaxFootprint = ComputeMaxFootprint();
	const uint64 SlotStride = MaxFootprint + PageSize;

	// The guards above make AlignedSize <= MaxFootprint, so this can't fire - it just catches a bad alignment slipping through.
	check(!bUseOverrunMode || AlignedSize <= MaxFootprint);

	// Reserve commit quota up front. Quota failures do not advance the cursor.
	if (!TryReserveCommitQuota(MaxFootprint))
	{
		return UsedMalloc->Malloc(Size, Alignment);
	}

	// Underrun puts the payload after a leading guard page; overrun puts it at the slot start with a trailing guard.
	const uint64 CommitOffset = LIKELY(bUseOverrunMode) ? 0 : PageSize;

	void* CommitBase = nullptr;
#if MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
	// Single block: re-probe block 0 every time - never latch past it, or a transient ring-full disables trapping.
	CommitBase = AddressSpaceStompDataBlocks[0].Malloc(SlotStride, CommitOffset, MaxFootprint);
#else
	// Relaxed: this index only steers callers toward a non-full block; per-block Malloc handles the real ordering.
	int64 LocalBlockIndex = CurrentAddressSpaceStompDataBlockIndex.load(std::memory_order_relaxed);
	while (CommitBase == nullptr && LocalBlockIndex < MaxAddressSpaceStompDataBlocks)
	{
		CommitBase = AddressSpaceStompDataBlocks[LocalBlockIndex].Malloc(SlotStride, CommitOffset, MaxFootprint);
		if (CommitBase == nullptr)
		{
			int64 WantedBlockIndex = LocalBlockIndex + 1;
			if (CurrentAddressSpaceStompDataBlockIndex.compare_exchange_weak(LocalBlockIndex, WantedBlockIndex, std::memory_order_relaxed))
			{
				LocalBlockIndex = WantedBlockIndex;
			}
		}
	}
#endif

	if (CommitBase == nullptr)
	{
		// All Stomp2 VA exhausted - release reserved quota and fall back.
		ReleaseCommitQuota(MaxFootprint);
		return UsedMalloc->Malloc(Size, Alignment);
	}

	void* ReturnedPointer;
	if (LIKELY(bUseOverrunMode))
	{
		// Payload flush against the trailing guard page at CommitBase + MaxFootprint; Free / GetAllocationSize recover
		// the size as (slot base + MaxFootprint) - payload.
		ReturnedPointer = reinterpret_cast<uint8*>(CommitBase) + MaxFootprint - AlignedSize;
	}
	else
	{
		// Payload page-aligned right after the leading guard page so ptr[-1] faults. The requested size is parked in
		// the last uint64 of the footprint for Free / GetAllocationSize / Realloc to read back.
		ReturnedPointer = CommitBase;
		*reinterpret_cast<uint64*>(reinterpret_cast<uint8*>(CommitBase) + MaxFootprint - sizeof(uint64)) = Size;
	}

#if !UE_BUILD_TEST && !UE_BUILD_SHIPPING
	memset(ReturnedPointer, 0, Size);
#endif

	return ReturnedPointer;
}

void* FMallocStomp2::Realloc(void* InPtr, SIZE_T NewSize, uint32 Alignment)
{
	void* Result = TryRealloc(InPtr, NewSize, Alignment);

	if (Result == nullptr && NewSize)
	{
		FPlatformMemory::OnOutOfMemory(NewSize, Alignment);
	}

	return Result;
}

void* FMallocStomp2::TryRealloc(void* InPtr, SIZE_T NewSize, uint32 Alignment)
{
	if (NewSize == 0U)
	{
		Free(InPtr);
		return nullptr;
	}

	// A block we do not own only moves into a trapped slot when its new size would be trapped. Otherwise it stays with the underlying allocator.
	if ((InPtr == nullptr || IsPartOf(InPtr) < 0) && ShouldPassThrough(NewSize, FMath::Max<uint32>(Alignment, 16U), PageSize))
	{
		return UsedMalloc->TryRealloc(InPtr, NewSize, Alignment);
	}

	void* ReturnPtr = nullptr;

	if (InPtr != nullptr)
	{
		ReturnPtr = TryMalloc(NewSize, Alignment);

		if (ReturnPtr != nullptr)
		{
			SIZE_T OldSize = 0;
			GetAllocationSize(InPtr, OldSize);
			FMemory::Memcpy(ReturnPtr, InPtr, FMath::Min(OldSize, NewSize));
			Free(InPtr);
		}
	}
	else
	{
		ReturnPtr = TryMalloc(NewSize, Alignment);
	}
	return ReturnPtr;
}

void FMallocStomp2::Free(void* InPtr)
{
	if (InPtr == nullptr)
	{
		return;
	}

	int Index = IsPartOf(InPtr);
	if (Index >= 0)
	{
		const uint64 MaxFootprint = ComputeMaxFootprint();

		// we own it, we can free it
#if !MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
		//Get the actual address space index, the one we got from IsPartOf is just the 1st one in a run of contiguous address space
		Index = FindAddressSpaceStompDataBlockIndex(InPtr, AddressSpaceStompDataBlocksRangeEntries[Index].StartIndex);
#endif
		FAddressSpaceStompDataBlock& Block = AddressSpaceStompDataBlocks[Index];

		// Both modes commit the whole footprint. Underrun's payload is the commit base; overrun commits from the slot
		// base, recovered by rounding the payload down to the slot grid.
		void* CommitBase;
		if (LIKELY(bUseOverrunMode))
		{
			const uint64 SlotStride = MaxFootprint + PageSize;
			const uint64 SlotBase = Block.StartAddress + (((uint64)InPtr - Block.StartAddress) / SlotStride) * SlotStride;
			CommitBase = reinterpret_cast<void*>(SlotBase);
		}
		else
		{
			CommitBase = InPtr;
		}

		// Double-free / free-of-decommitted guard (single block only - multi-block never reuses VA). Test the slot's
		// committed base, not InPtr: a zero-byte overrun allocation returns a pointer seated on the trailing guard page
		// (which is never marked committed), so testing InPtr would false-trip. CommitBase is always a live committed
		// page for a live slot - the slot base in overrun mode, the payload page in underrun mode.
#if MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
		if (!Block.IsPageCommitted((uint64)CommitBase))
		{
			UE_LOGF(LogMemory, Fatal, "MallocStomp2: double free or free of decommitted address %p", InPtr);
		}
#endif

		Block.Free(CommitBase, MaxFootprint);
		ReleaseCommitQuota(MaxFootprint);
	}
	else
	{
		UsedMalloc->Free(InPtr);
	}
}

bool FMallocStomp2::GetAllocationSize(void * InPtr, SIZE_T &SizeOut)
{
	if(InPtr == nullptr)
	{
		SizeOut = 0U;
	}
	else
	{

		int Index = IsPartOf(InPtr);
		if (Index >= 0)
		{
			const uint64 MaxFootprint = ComputeMaxFootprint();
			if (LIKELY(bUseOverrunMode))
			{
				// Overrun: payload is flush against the guard at slot base + MaxFootprint; the aligned span is the usable size.
#if !MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
				Index = FindAddressSpaceStompDataBlockIndex(InPtr, AddressSpaceStompDataBlocksRangeEntries[Index].StartIndex);
#endif
				const uint64 BlockStart = AddressSpaceStompDataBlocks[Index].StartAddress;
				const uint64 SlotStride = MaxFootprint + PageSize;
				const uint64 SlotBase = BlockStart + (((uint64)InPtr - BlockStart) / SlotStride) * SlotStride;
				SizeOut = (SlotBase + MaxFootprint) - (uint64)InPtr;
			}
			else
			{
				// Underrun: requested size parked in the last uint64 of the footprint.
				SizeOut = *reinterpret_cast<uint64*>((uint64)InPtr + MaxFootprint - sizeof(uint64));
			}
		}
		else
		{
			return UsedMalloc->GetAllocationSize(InPtr, SizeOut);
		}
	}

	return true;
}

static int32 CDECL qsort_compare_FAddressSpaceStompDataBlock(const void* A, const void* B)
{
	const FMallocStomp2::FAddressSpaceStompDataBlock* Element1 = (const FMallocStomp2::FAddressSpaceStompDataBlock*)A;
	const FMallocStomp2::FAddressSpaceStompDataBlock* Element2 = (const FMallocStomp2::FAddressSpaceStompDataBlock*)B;
	if (Element1->StartAddress < Element2->StartAddress)
	{
		return -1;
	}
	return 1;
}


int FORCENOINLINE FMallocStomp2::IsPartOf(void* InPtr)
{
	uint64 Ptr = (uint64)InPtr;

#if MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
	// Single block: the address is ours iff it lies within the one reserved VA range.
	const FAddressSpaceStompDataBlock& Block = AddressSpaceStompDataBlocks[0];
	return (Ptr >= Block.StartAddress && Ptr < Block.EndAddress) ? 0 : -1;
#else
	// Binary chop our way through the list of block ranges
	int Offset = NumberOfRangeEntries;
	int Start = 0;
	while (Offset > 0 )
	{

		int LeftoverSize = Offset % 2;
		Offset /= 2;

		const int32 CheckIndex = Start + Offset;

		if (Ptr >= AddressSpaceStompDataBlocksRangeEntries[CheckIndex].EndAddress)
		{
			Start = CheckIndex + LeftoverSize;
		}
		else if (Ptr >= AddressSpaceStompDataBlocksRangeEntries[CheckIndex].StartAddress)
		{
			// found a match
			return CheckIndex;
		}
	}
	return -1;
#endif
}

int FMallocStomp2::FindAddressSpaceStompDataBlockIndex(void* InPtr, int Index)
{
	uint64 Ptr = (uint64)InPtr;
	for (; Index < MaxAddressSpaceStompDataBlocks; ++Index)
	{
		if ( Ptr < AddressSpaceStompDataBlocks[Index].EndAddress )
		{
			break;
		}
	}
	return Index;
}

FORCENOINLINE void FMallocStomp2::Init()
{
	// Guard pages and commits are PageSize-granular; this must be a whole number of the block's commit granules or commits would slide/grow over the guard or neighbours.
	checkf(PageSize % FPlatformMemory::FPlatformVirtualMemoryBlock::GetCommitAlignment() == 0,
		TEXT("MallocStomp2: page size %llu is not a multiple of the virtual block commit alignment %llu"),
		(uint64)PageSize, (uint64)FPlatformMemory::FPlatformVirtualMemoryBlock::GetCommitAlignment());

	DisableTlsSlot = FPlatformTLS::AllocTlsSlot();

	CurrentAddressSpaceStompDataBlockIndex = 0;
	SIZE_T AddressSpaceReserved = 0;
	int InitializedBlocks = 0;
	for ( ; InitializedBlocks < MaxAddressSpaceStompDataBlocks; ++InitializedBlocks)
	{
		if (AddressSpaceStompDataBlocks[InitializedBlocks].Init())
		{
			AddressSpaceReserved += AddressSpaceStompDataBlocks[InitializedBlocks].Size;
			if (AddressSpaceReserved >= TargetAddressSpaceToReserve)
			{
				break;
			}
		}
		else
		{
			break;
		}
	}

	UE_LOGF(LogMemory, Log, "MallocStomp2: initialized %d block(s), %llu GB total reserved virtual address space",
		InitializedBlocks, uint64(AddressSpaceReserved) >> 30);

#if MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
	if (InitializedBlocks > 0)
	{
		// One atomic bit per page tracks commit state for the ring wrap, replacing the per-scan IsCommitted() syscall.
		FAddressSpaceStompDataBlock& Block = AddressSpaceStompDataBlocks[0];
		const SIZE_T NumPages = Block.Size / PageSize;
		const SIZE_T NumWords = (NumPages + 63) / 64;
		const SIZE_T BitmapBytes = NumWords * sizeof(std::atomic<uint64>);
		Block.PageSizeForBits = PageSize;
		Block.CommittedPageBits = (std::atomic<uint64>*)FMemory::Malloc(BitmapBytes);
		FMemory::Memzero(Block.CommittedPageBits, BitmapBytes);
		UE_LOGF(LogMemory, Log, "MallocStomp2: single block VA [0x%016llX - 0x%016llX], committed-page bitmap = %llu KB (%llu pages, %llu GB VA, %llu KB granularity)",
			uint64(Block.StartAddress), uint64(Block.EndAddress),
			(uint64)BitmapBytes >> 10, (uint64)NumPages, (uint64)(Block.Size >> 30), (uint64)(PageSize >> 10));
	}
#endif

	for (int i = InitializedBlocks; i < MaxAddressSpaceStompDataBlocks; ++i)
	{
		memset(&AddressSpaceStompDataBlocks[i], 0, sizeof(AddressSpaceStompDataBlocks[i]));
	}

	// Sort AddressSpaceStompDataBlocks by increasing start address
	// We use qsort rather than Algo::sort because we have an atomic in the address space block, qsort moves things with memcpy, Algo::Sort uses move operators which are explicitly removed from atomic items
	// Its ok though as on most platforms the atomic is just a naked uint64, on some platforms it might well have locking objects, which can't be copied.
	qsort(&AddressSpaceStompDataBlocks, InitializedBlocks, sizeof(FAddressSpaceStompDataBlock), qsort_compare_FAddressSpaceStompDataBlock); //-V781

#if !MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
	if (InitializedBlocks > 0)
	{
		const FAddressSpaceStompDataBlock& FirstBlock = AddressSpaceStompDataBlocks[0];
		const FAddressSpaceStompDataBlock& LastBlock = AddressSpaceStompDataBlocks[InitializedBlocks - 1];
		UE_LOGF(LogMemory, Log, "MallocStomp2: first block VA [0x%016llX - 0x%016llX], last block VA [0x%016llX - 0x%016llX]",
			uint64(FirstBlock.StartAddress), uint64(FirstBlock.EndAddress),
			uint64(LastBlock.StartAddress), uint64(LastBlock.EndAddress));
	}
#endif

	NumberOfRangeEntries = 0;

	// to help search the address spaces we store a list of contiguous runs
	for (int Index = 0; Index < InitializedBlocks; )
	{
		int EndOfRunIndex = Index;
		while (EndOfRunIndex < MaxAddressSpaceStompDataBlocks - 1)
		{
			if (AddressSpaceStompDataBlocks[EndOfRunIndex].EndAddress == AddressSpaceStompDataBlocks[EndOfRunIndex+1].StartAddress)
			{
				// Memory is contiguous
				EndOfRunIndex++;
			}
			else
			{
				break;
			}
		}

		AddressSpaceStompDataBlocksRangeEntries[NumberOfRangeEntries].StartAddress = AddressSpaceStompDataBlocks[Index].StartAddress;
		AddressSpaceStompDataBlocksRangeEntries[NumberOfRangeEntries].EndAddress = AddressSpaceStompDataBlocks[EndOfRunIndex].EndAddress;
		AddressSpaceStompDataBlocksRangeEntries[NumberOfRangeEntries].StartIndex = Index;
		AddressSpaceStompDataBlocksRangeEntries[NumberOfRangeEntries].EndIndex = EndOfRunIndex;
		NumberOfRangeEntries++;
		Index = EndOfRunIndex + 1;
	}
}

FMalloc* FMallocStomp2::OverrideIfEnabled(FMalloc* InUsedAlloc, const TCHAR* CommandLine)
{
	if (GMallocStomp2Enabled && GMallocStomp2 == nullptr)
	{
#if PLATFORM_MICROSOFT
		if (CommandLine == nullptr)
		{
			CommandLine = ::GetCommandLineW();
		}
#endif
		bool bUseUnderrunMode = false;

		if (CommandLine != nullptr)
		{
			FParse::Value(CommandLine, TEXT("MallocStomp2MinSize="), MinSize);
			FParse::Value(CommandLine, TEXT("MallocStomp2MaxSize="), MaxSize);
			bUseUnderrunMode = FParse::Param(CommandLine, TEXT("MallocStomp2UnderrunMode"));
		}

		GMallocStomp2 = new FMallocStomp2(InUsedAlloc, !bUseUnderrunMode);
		GMallocStomp2->Init();
		return GMallocStomp2;
	}
	return InUsedAlloc;
}

static void EnableMallocStomp2(const TArray<FString>& Args)
{
	GMallocStomp2Enabled = true;
}
FAutoConsoleCommand GMallocStomp2Enable(TEXT("MallocStomp2.Enable"), TEXT("Enable MallocStomp2"), FConsoleCommandWithArgsDelegate::CreateStatic(EnableMallocStomp2));

static void DisableMallocStomp2(const TArray<FString>& Args)
{
	GMallocStomp2Enabled = false;
}
FAutoConsoleCommand GMallocStomp2Disable(TEXT("MallocStomp2.Disable"), TEXT("Disable MallocStomp2"), FConsoleCommandWithArgsDelegate::CreateStatic(DisableMallocStomp2));

// MinSize/MaxSize fix the slot stride and where Free looks for a block's metadata, so the window may only change when
// (a) trapping is off and (b) nothing tracked is still live. Changing it under a live allocation would move where Free
// expects that block's metadata - silent heap corruption in underrun mode - so we refuse the change instead.
static bool MallocStomp2CanChangeSizeWindow()
{
	if (GMallocStomp2RuntimeEnabled)
	{
		UE_LOGF(LogMemory, Warning, "MallocStomp2: MinSize/MaxSize are frozen while trapping is enabled - set MallocStomp2.RuntimeEnabled 0 first.");
		return false;
	}

	const int64 LiveBytes = GMallocStomp2CommittedBytes.load(std::memory_order_relaxed);
	if (LiveBytes != 0)
	{
		UE_LOGF(LogMemory, Warning, "MallocStomp2: refusing to change MinSize/MaxSize with %lld bytes of tracked allocations still live - Free would look for their metadata at the wrong place. Restart with the new size on the command line instead.", (long long)LiveBytes);
		return false;
	}

	return true;
}

static void MallocStomp2SetMinSize(const TArray<FString>& Args)
{
	if (GMallocStomp2 != nullptr && Args.Num() && MallocStomp2CanChangeSizeWindow())
	{
		GMallocStomp2->MinSize = FCString::Atoi64(*Args[0]);
	}
}
FAutoConsoleCommand GMallocStomp2SetMinSize(TEXT("MallocStomp2.MinSize"), TEXT("Set the minimum size MallocStomp2 should track"), FConsoleCommandWithArgsDelegate::CreateStatic(MallocStomp2SetMinSize));

static void MallocStomp2SetMaxSize(const TArray<FString>& Args)
{
	if (GMallocStomp2 != nullptr && Args.Num() && MallocStomp2CanChangeSizeWindow())
	{
		GMallocStomp2->MaxSize = FCString::Atoi64(*Args[0]);
	}
}
FAutoConsoleCommand GMallocStomp2SetMaxSize(TEXT("MallocStomp2.MaxSize"), TEXT("Set the maximum size MallocStomp2 should track"), FConsoleCommandWithArgsDelegate::CreateStatic(MallocStomp2SetMaxSize));

// Shared setup for the MallocStomp2.Test.* commands. Parses the requested allocation size from Args[0], makes sure
// the tracked size window covers that allocation (narrowing it to [size, size+32) only when it doesn't already),
// enables trapping, and returns a fresh zeroed block. Returns nullptr (after logging) if MallocStomp2 isn't
// installed, no size was provided, or the window would need to change under still-live tracked allocations.
static void* MallocStomp2TestAlloc(const TArray<FString>& Args, SIZE_T& OutSize)
{
	OutSize = 0;
	if (GMallocStomp2 == nullptr)
	{
		UE_LOGF(LogMemory, Warning, "MallocStomp2 is not installed. Launch with -stomp2malloc to enable it at startup.");
		return nullptr;
	}
	if (Args.Num() == 0)
	{
		UE_LOGF(LogMemory, Warning, "MallocStomp2 test: expected an allocation size as the first argument.");
		return nullptr;
	}

	OutSize = FCString::Atoi64(*Args[0]);
	if (OutSize < FMallocStomp2::MinSize || OutSize >= FMallocStomp2::MaxSize)
	{
		// The current window doesn't track this size, so narrow it to the requested allocation. Unlike the
		// MinSize/MaxSize commands, don't require trapping to be disabled first: with nothing tracked still live
		// there is no Free to misdirect, so the window can be swapped directly and tests run in one step.
		if (GMallocStomp2CommittedBytes.load(std::memory_order_relaxed) != 0)
		{
			UE_LOGF(LogMemory, Warning, "MallocStomp2 test: refusing to change the tracked size window with tracked allocations still live - set MallocStomp2.RuntimeEnabled 0 and let them drain first.");
			return nullptr;
		}
		FMallocStomp2::MinSize = OutSize;
		FMallocStomp2::MaxSize = OutSize + 32;
	}
	GMallocStomp2RuntimeEnabled = 1;

	void* Ptr = FMemory::Malloc(OutSize);
	FMemory::Memzero(Ptr, OutSize);
	return Ptr;
}

// Runs Action on the game ticker a few frames later, so the crash stack points at the access, not the console command.
static void MallocStomp2RunAfterFrames(int32 NumFrames, TFunction<void()> Action)
{
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([NumFrames, Action = MoveTemp(Action)](float) mutable -> bool
	{
		if (--NumFrames > 0)
		{
			return true; // keep ticking
		}
		Action();
		return false;
	}));
}

// MallocStomp2.Test.Corruption <size> [offset]: allocate <size>, then stomp Ptr[offset] (offset < 0 underruns;
// defaults to the aligned payload size, the first byte of the trailing guard page). There is no sentinel: only
// guard-page hits fault, writes inside the alignment padding (size..Align(size, 16)) go undetected.
static void MallocStomp2TestCorruption(const TArray<FString>& Args)
{
	SIZE_T Size = 0;
	void* Ptr = MallocStomp2TestAlloc(Args, Size);
	if (Ptr == nullptr)
	{
		return;
	}

	const int64 Offset = (Args.Num() > 1) ? FCString::Atoi64(*Args[1]) : int64(Align(Size, 16));

	MallocStomp2RunAfterFrames(3, [Ptr, Offset]()
	{
		static_cast<uint8*>(Ptr)[Offset] = 0;
		FMemory::Free(Ptr);
	});
}
FAutoConsoleCommand GMallocStomp2TestCorruption(
	TEXT("MallocStomp2.Test.Corruption"),
	TEXT("Provoke an overrun/underrun. Args: <allocation size> [byte offset, negative = underrun]"),
	FConsoleCommandWithArgsDelegate::CreateStatic(MallocStomp2TestCorruption));

// MallocStomp2.Test.UseAfterFree <size>: allocate <size>, free it, then write to it - the decommitted page faults.
static void MallocStomp2TestUseAfterFree(const TArray<FString>& Args)
{
	SIZE_T Size = 0;
	void* Ptr = MallocStomp2TestAlloc(Args, Size);
	if (Ptr == nullptr)
	{
		return;
	}

	FMemory::Free(Ptr);

	MallocStomp2RunAfterFrames(3, [Ptr, Size]()
	{
		FMemory::Memzero(Ptr, Size); //-V774
	});
}
FAutoConsoleCommand GMallocStomp2TestUseAfterFree(
	TEXT("MallocStomp2.Test.UseAfterFree"),
	TEXT("Provoke a use-after-free. Args: <allocation size>"),
	FConsoleCommandWithArgsDelegate::CreateStatic(MallocStomp2TestUseAfterFree));

#if MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB
// MallocStomp2.Test.DoubleFree <size>: allocate <size>, free it, then free it again - the decommit guard traps the
// second free. Only meaningful (and only compiled) in single-block mode, which is where that guard exists.
static void MallocStomp2TestDoubleFree(const TArray<FString>& Args)
{
	SIZE_T Size = 0;
	void* Ptr = MallocStomp2TestAlloc(Args, Size);
	if (Ptr == nullptr)
	{
		return;
	}

	FMemory::Free(Ptr);

	MallocStomp2RunAfterFrames(3, [Ptr]()
	{
		FMemory::Free(Ptr);
	});
}
FAutoConsoleCommand GMallocStomp2TestDoubleFree(
	TEXT("MallocStomp2.Test.DoubleFree"),
	TEXT("Provoke a double free. Args: <allocation size>"),
	FConsoleCommandWithArgsDelegate::CreateStatic(MallocStomp2TestDoubleFree));
#endif // MALLOC_STOMP2_SINGLE_BLOCK_SIZE_GB

#endif //WITH_MALLOC_STOMP2