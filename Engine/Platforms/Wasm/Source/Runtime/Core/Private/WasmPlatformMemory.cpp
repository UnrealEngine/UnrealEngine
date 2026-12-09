// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	WasmPlatformMemory.cpp: Wasm platform memory functions
=============================================================================*/

#include "WasmPlatformMemory.h"
#include "HAL/MallocBinned.h"
#include "HAL/MallocAnsi.h"
#include "HAL/MallocMimalloc.h"
#include "Misc/CoreStats.h"
#include "CoreGlobals.h"

#include "emscripten/console.h"
#include <emscripten/heap.h>
#include <malloc.h>
#include <atomic>

void FWasmPlatformMemory::Init()
{
	FGenericPlatformMemory::Init();

	const FPlatformMemoryConstants& MemoryConstants = FPlatformMemory::GetConstants();
	UE_LOGF(LogInit, Log, "Memory total: Physical=%.1fGB (%dGB approx) ",
		(double)MemoryConstants.TotalPhysical / 1024.0f / 1024.0f / 1024.0f,
		MemoryConstants.TotalPhysicalGB);
}

const FPlatformMemoryConstants& FWasmPlatformMemory::GetConstants()
{
	static FPlatformMemoryConstants MemoryConstants;

	if( MemoryConstants.TotalPhysical == 0 )
	{
		// Gather platform memory stats.
#if ENABLE_WEBGPU_DEVTOOLS
		uint64 GTotalMemoryAvailable = 3000ll * 1024 * 1024; //EM_ASM_INT(return Module.INITIAL_TOTAL_MEMORY; );
#else
		uint64 GTotalMemoryAvailable = EM_ASM_INT( return Module.INITIAL_TOTAL_MEMORY; );
#endif

		MemoryConstants.TotalPhysical = GTotalMemoryAvailable;
		MemoryConstants.TotalPhysicalGB = (MemoryConstants.TotalPhysical + 1024 * 1024 * 1024 - 1) / 1024 / 1024 / 1024;
	}

	MemoryConstants.PageSize = 64 * 1024; // 64KiB

	return MemoryConstants;
}

FPlatformMemoryStats FWasmPlatformMemory::GetStats()
{
	// The wasm heap is the process memory: in use is what the allocator has handed out, the rest of the heap is reserved
	static std::atomic<uint64> PeakUsed = 0;
	const struct mallinfo Info = mallinfo();
	const uint64 HeapSize = uint64(emscripten_get_heap_size());
	const uint64 Used = uint64(Info.uordblks);
	uint64 Peak = PeakUsed.load(std::memory_order_relaxed);
	while (Used > Peak && !PeakUsed.compare_exchange_weak(Peak, Used, std::memory_order_relaxed))
	{
	}

	FPlatformMemoryStats MemoryStats;
	MemoryStats.TotalPhysical = GetConstants().TotalPhysical;
	MemoryStats.TotalVirtual = MemoryStats.TotalPhysical;
	MemoryStats.UsedPhysical = Used;
	MemoryStats.PeakUsedPhysical = FMath::Max(Used, Peak);
	MemoryStats.UsedVirtual = HeapSize;
	MemoryStats.PeakUsedVirtual = HeapSize;
	MemoryStats.AvailablePhysical = MemoryStats.TotalPhysical > Used ? MemoryStats.TotalPhysical - Used : 0;
	MemoryStats.AvailableVirtual = MemoryStats.TotalVirtual > HeapSize ? MemoryStats.TotalVirtual - HeapSize : 0;
	return MemoryStats;
}


FMalloc* FWasmPlatformMemory::BaseAllocator()
{
#if MIMALLOC_ENABLED
	// Per-thread heaps: the C allocator's one global lock serialized every engine thread
	return new FMallocMimalloc();
#else
	return new FMallocAnsi();
#endif
}

void* FWasmPlatformMemory::BinnedAllocFromOS( SIZE_T Size )
{
	return FMemory::Malloc(Size, 16);
}

void FWasmPlatformMemory::BinnedFreeToOS( void* Ptr, SIZE_T Size )
{
	FMemory::Free(Ptr);
}

size_t FWasmPlatformMemory::FPlatformVirtualMemoryBlock::GetVirtualSizeAlignment()
{
	constexpr SIZE_T FallbackPageSize = 8 * 1024; // 8KiB
	static SIZE_T OSPageSize = FPlatformMemory::GetConstants().PageSize;
	return FMath::Max(OSPageSize, FallbackPageSize);
}

size_t FWasmPlatformMemory::FPlatformVirtualMemoryBlock::GetCommitAlignment()
{
	static SIZE_T OSPageSize = FPlatformMemory::GetConstants().PageSize;
	return OSPageSize;
}

FWasmPlatformMemory::FPlatformVirtualMemoryBlock FWasmPlatformMemory::FPlatformVirtualMemoryBlock::AllocateVirtual(size_t InSize, size_t InAlignment)
{
	// Linear memory has no reserve/commit split: a reservation is an aligned heap allocation
	FPlatformVirtualMemoryBlock Result;
	InSize = Align(InSize, GetVirtualSizeAlignment());
	Result.VMSizeDivVirtualSizeAlignment = InSize / GetVirtualSizeAlignment();
	const size_t Alignment = FMath::Max(InAlignment, GetVirtualSizeAlignment());
	Result.Ptr = aligned_alloc(Alignment, Result.GetActualSize());
	if (!Result.Ptr)
	{
		FPlatformMemory::OnOutOfMemory(Result.GetActualSize(), Alignment);
	}
	return Result;
}

void FWasmPlatformMemory::FPlatformVirtualMemoryBlock::FreeVirtual()
{
	if (Ptr)
	{
		check(GetActualSize() > 0);
		free(Ptr);
		Ptr = nullptr;
		VMSizeDivVirtualSizeAlignment = 0;
	}
}

void FWasmPlatformMemory::FPlatformVirtualMemoryBlock::Commit(size_t InOffset, size_t InSize)
{
	// TODO
}

void FWasmPlatformMemory::FPlatformVirtualMemoryBlock::Decommit(size_t InOffset, size_t InSize)
{
}
