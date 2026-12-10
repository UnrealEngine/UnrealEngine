// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MallocMimalloc.cpp: MiMalloc
=============================================================================*/

#include "HAL/MallocMimalloc.h"

// Only use for supported platforms
#if MIMALLOC_ENABLED

#include "HAL/UnrealMemory.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/VirtualAllocPageStatus.h"
#include "Math/UnrealMathUtility.h"
#include "Thirdparty/IncludeMiMalloc.h"

#include <new>

#if PLATFORM_MAC
#include "Templates/AlignmentTemplates.h"
#endif

// The mi_option_set blocks below are version specific, so a newer mimalloc would silently get no options set.
#if MI_MALLOC_VERSION > 30302
#	error "MI_MALLOC_VERSION is newer than 3.3.2! Please update the mi_option_set blocks in this file for this version of mimalloc."
#endif

/** Value we fill a memory block with after it is free, in UE_BUILD_DEBUG **/
#define DEBUG_FILL_FREED (0xdd)

/** Value we fill a new memory block with, in UE_BUILD_DEBUG **/
#define DEBUG_FILL_NEW (0xcd)

// Dramatically reduce memory zeroing and page faults during alloc intense workloads
// by keeping freed pages for a little while instead of releasing them
// right away to the OS, effectively acting like a scratch buffer 
// until pages are both freed and inactive for the delay specified
// in milliseconds.
int32 GMiMallocMemoryResetDelay = 10000;

namespace UE::Mimalloc
{
	static void ApplyMemoryResetDelayChange(IConsoleVariable* InConsolveVariable = nullptr)
	{
		mi_option_set(mi_option_reset_delay, GMiMallocMemoryResetDelay);
	}

	static FAutoConsoleVariableRef CVarMiMallocMemoryResetDelay(
		TEXT("mi.MemoryResetDelay"),
		GMiMallocMemoryResetDelay,
		TEXT("The time in milliseconds to keep recently freed memory pages inside the process for reuse. This can dramatically reduce OS overhead of memory zeroing and page faults during alloc intense workloads."),
		FConsoleVariableDelegate::CreateStatic(&UE::Mimalloc::ApplyMemoryResetDelayChange),
		ECVF_Default
	);

#if UE_VIRTUALALLOC_PAGE_STATUS_ENABLED && MI_MALLOC_VERSION == 212
	static FVirtualAllocPageStatus& GetOsTrackingPageStatus()
	{
		// Intentionally leaked: the mimalloc hooks are never uninstalled, so threads that are still running
		// during static destruction may still call into it.
		alignas(FVirtualAllocPageStatus) static uint8 Storage[sizeof(FVirtualAllocPageStatus)];
		static FVirtualAllocPageStatus* PageStatus = new (Storage) FVirtualAllocPageStatus();
		return *PageStatus;
	}

	static void TrackOsPages(void* Ptr, size_t Size, bool bCommitted)
	{
		if (!FLowLevelMemTracker::IsEnabled())
		{
			return;
		}
		int64 DeltaSize = GetOsTrackingPageStatus().MarkChangedAndReturnDeltaSize(Ptr, Size, bCommitted);
		if (DeltaSize != 0)
		{
			LLM_PLATFORM_SCOPE(ELLMTag::FMalloc);
			FLowLevelMemTracker::Get().OnLowLevelChangeInMemoryUse(ELLMTracker::Platform, DeltaSize);
		}
	}

	// Called when OS memory was allocated.
	static void OnAlloc(void* Ptr, size_t Size, bool bIsLarge, bool bCommitted)
	{
		if (bCommitted)
		{
			TrackOsPages(Ptr, Size, true);
		}
	}

	// Called when OS memory is about to be freed.
	static void OnFree(void* Ptr, size_t Size)
	{
		TrackOsPages(Ptr, Size, false);
	}

	// Called when OS memory was committed.
	static void OnCommit(void* Ptr, size_t Size)
	{
		TrackOsPages(Ptr, Size, true);
	}

	// Called when OS memory was decommitted or purged.
	static void OnDecommit(void* Ptr, size_t Size, bool /*bNeedsRecommit*/)
	{
		TrackOsPages(Ptr, Size, false);
	}

	static void SetupTrackingIfAvailable()
	{
		mi_ext_os_tracking_t hooks {};
		hooks.on_alloc    = OnAlloc;
		hooks.on_free     = OnFree;
		hooks.on_commit   = OnCommit;
		hooks.on_decommit = OnDecommit;
		mi_ext_set_os_tracking(&hooks);
	}

	static int64 GetTrackedCommittedBytes()
	{
		return FLowLevelMemTracker::IsEnabled() ? static_cast<int64>(GetOsTrackingPageStatus().GetCommittedSize()) : -1;
	}
#else
	static void SetupTrackingIfAvailable() {}

	static int64 GetTrackedCommittedBytes()
	{
		return -1;
	}
#endif
} // namespace UE::Mimalloc

int64 FMallocMimalloc::GetLLMTrackedCommittedBytes()
{
	return UE::Mimalloc::GetTrackedCommittedBytes();
}

FMallocMimalloc::FMallocMimalloc()
{
	// It is critical that mi_process_init is called prior to FPlatformMemory::MiMallocInit.  There is 
	// no locking when setting the virtual allocation function pointers so by invoking mi_process_init 
	UE::Mimalloc::SetupTrackingIfAvailable();

#if AGGRESSIVE_MEMORY_SAVING && MI_MALLOC_VERSION == 30302
	// Abandon full pages to the arena instead of retaining them, so they can be purged on the
	// last cross-thread free. Must be set before mi_process_init snapshots it into the main theap.
	mi_option_set(mi_option_page_full_retain, 0);
#endif

	// It is critical that mi_process_init is called prior to FPlatformMemory::MiMallocInit.  There is
	// no locking when setting the virtual allocation function pointers so by invoking mi_process_init
	// here, we eliminate the chance of a race condition.
	mi_process_init();
	FPlatformMemory::MiMallocInit();

	UE::Mimalloc::ApplyMemoryResetDelayChange();

#if AGGRESSIVE_MEMORY_SAVING
#	if MI_MALLOC_VERSION == 212
		mi_option_set(mi_option_deprecated_page_reset, 1);
		mi_option_set(mi_option_abandoned_page_purge, 1);
		mi_option_set(mi_option_deprecated_segment_reset, 1);
		mi_option_set(mi_option_purge_delay, 0);
		mi_option_set(mi_option_eager_commit_delay, 4);
#	elif MI_MALLOC_VERSION == 200
		mi_option_set(mi_option_reset_decommits, 1);
		mi_option_set(mi_option_page_reset, 1);
		mi_option_set(mi_option_abandoned_page_reset, 1);
		mi_option_set(mi_option_segment_reset, 1);
		mi_option_set(mi_option_reset_delay, 0);
		mi_option_set(mi_option_segment_decommit_delay, 0);
		mi_option_set(mi_option_eager_commit_delay, 4);
#	elif MI_MALLOC_VERSION == 30302
		mi_option_set(mi_option_purge_delay, 0);            // decommit at free time
		mi_option_set(mi_option_arena_purge_mult, 1);       // don't scale purge_delay (already the default)
		mi_option_set(mi_option_page_commit_on_demand, 1);  // v3 stand-in for eager_commit_delay
		mi_option_set(mi_option_generic_collect, 1000);     // age out retired pages sooner
#	else
#		error "Unknown MI_MALLOC_VERSION! Please add the equivalent mi_option_set block for this version of mimalloc."
#	endif
#endif
}

void* FMallocMimalloc::TryMalloc( SIZE_T Size, uint32 Alignment )
{
#if !UE_BUILD_SHIPPING
	uint64 LocalMaxSingleAlloc = MaxSingleAlloc.Load(EMemoryOrder::Relaxed);
	if (LocalMaxSingleAlloc != 0 && Size > LocalMaxSingleAlloc)
	{
		return nullptr;
	}
#endif

	void* NewPtr = nullptr;

	if (Alignment != DEFAULT_ALIGNMENT)
	{
		Alignment = FMath::Max(uint32(Size >= 16 ? 16 : 8), Alignment);
		NewPtr = mi_malloc_aligned(Size, Alignment);
	}
	else
	{
		NewPtr = mi_malloc_aligned(Size, uint32(Size >= 16 ? 16 : 8));
	}

#if UE_BUILD_DEBUG
	if (Size && NewPtr != nullptr)
	{
		FMemory::Memset(NewPtr, DEBUG_FILL_NEW, mi_usable_size(NewPtr));
	}
#endif

	return NewPtr;
}

void* FMallocMimalloc::Malloc(SIZE_T Size, uint32 Alignment)
{
	void* Result = TryMalloc(Size, Alignment);

	if (Result == nullptr && Size)
	{
		OutOfMemory(Size, Alignment);
	}

	return Result;
}

void* FMallocMimalloc::TryRealloc(void* Ptr, SIZE_T NewSize, uint32 Alignment)
{
#if !UE_BUILD_SHIPPING
	uint64 LocalMaxSingleAlloc = MaxSingleAlloc.Load(EMemoryOrder::Relaxed);
	if (LocalMaxSingleAlloc != 0 && NewSize > LocalMaxSingleAlloc)
	{
		return nullptr;
	}
#endif

#if UE_BUILD_DEBUG
	SIZE_T OldSize = 0;
	if (Ptr)
	{
		OldSize = mi_malloc_size(Ptr);
		if (NewSize < OldSize)
		{
			FMemory::Memset((uint8*)Ptr + NewSize, DEBUG_FILL_FREED, OldSize - NewSize); 
		}
	}
#endif
	void* NewPtr = nullptr;

	if (NewSize == 0)
	{
		mi_free(Ptr);

		return nullptr;
	}

#if PLATFORM_MAC
	// macOS expects all allocations to be aligned to 16 bytes, so on Mac we always have to use mi_realloc_aligned
	Alignment = AlignArbitrary(FMath::Max((uint32)16, Alignment), (uint32)16);
	NewPtr	= mi_realloc_aligned(Ptr, NewSize, Alignment);
#else
	if (Alignment != DEFAULT_ALIGNMENT)
	{
		Alignment = FMath::Max(NewSize >= 16 ? (uint32)16 : (uint32)8, Alignment);
		NewPtr = mi_realloc_aligned(Ptr, NewSize, Alignment);
	}
	else
	{
		NewPtr = mi_realloc(Ptr, NewSize);
	}
#endif
#if UE_BUILD_DEBUG
	if (NewPtr && NewSize > OldSize )
	{
		FMemory::Memset((uint8*)NewPtr + OldSize, DEBUG_FILL_NEW, mi_usable_size(NewPtr) - OldSize);
	}
#endif

	return NewPtr;
}

void* FMallocMimalloc::Realloc(void* Ptr, SIZE_T NewSize, uint32 Alignment)
{
	void* Result = TryRealloc(Ptr, NewSize, Alignment);

	if (Result == nullptr && NewSize)
	{
		OutOfMemory(NewSize, Alignment);
	}

	return Result;
}

void FMallocMimalloc::Free( void* Ptr )
{
	if( !Ptr )
	{
		return;
	}
#if UE_BUILD_DEBUG
	FMemory::Memset(Ptr, DEBUG_FILL_FREED, mi_usable_size(Ptr));
#endif
	mi_free(Ptr);
}

void* FMallocMimalloc::MallocZeroed(SIZE_T Size, uint32 Alignment)
{
	void* Result = TryMallocZeroed(Size, Alignment);

	if (Result == nullptr && Size)
	{
		OutOfMemory(Size, Alignment);
	}

	return Result;
}

void* FMallocMimalloc::TryMallocZeroed(SIZE_T Size, uint32 Alignment)
{
#if !UE_BUILD_SHIPPING
	uint64 LocalMaxSingleAlloc = MaxSingleAlloc.Load(EMemoryOrder::Relaxed);
	if (LocalMaxSingleAlloc != 0 && Size > LocalMaxSingleAlloc)
	{
		return nullptr;
	}
#endif

	void* NewPtr = nullptr;

	if (Alignment != DEFAULT_ALIGNMENT)
	{
		Alignment = FMath::Max(uint32(Size >= 16 ? 16 : 8), Alignment);
		NewPtr = mi_zalloc_aligned(Size, Alignment);
	}
	else
	{
		NewPtr = mi_zalloc_aligned(Size, uint32(Size >= 16 ? 16 : 8));
	}

	return NewPtr;
}

bool FMallocMimalloc::GetAllocationSize(void *Original, SIZE_T &SizeOut)
{
	SizeOut = mi_malloc_size(Original);
	return true;
}

void FMallocMimalloc::Trim(bool bTrimThreadCaches)
{
	mi_collect(bTrimThreadCaches);
}

#undef DEBUG_FILL_FREED
#undef DEBUG_FILL_NEW

#endif // MIMALLOC_ENABLED
