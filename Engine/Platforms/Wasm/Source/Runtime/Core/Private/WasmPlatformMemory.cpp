// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P1.2, D12): memory on Wasm.

#include "WasmPlatformMemory.h"
#include "HAL/MallocAnsi.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AssertionMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/AlignmentTemplates.h"
#include <emscripten/heap.h>
#include <malloc.h>
#include <stdlib.h>

// w169 (browser-lanes.md B2): the link's malloc (-sMALLOC, WasmTargetRules.WasmMalloc), a string literal from the
// toolchain; FMallocAnsi wraps it, so the engine's own allocator name reads ANSI whichever it is
#ifndef WASM_MALLOC_NAME
#define WASM_MALLOC_NAME "unknown"
#endif

void FWasmPlatformMemory::Init()
{
	FGenericPlatformMemory::Init();
	const FPlatformMemoryConstants& MemoryConstants = FPlatformMemory::GetConstants();
	UE_LOGF(LogInit, Log, "Memory: wasm heap %.1f MB now, %.1f MB maximum, page size %zu, allocator %s",
		double(emscripten_get_heap_size()) / (1024.0 * 1024.0), double(MemoryConstants.TotalPhysical) / (1024.0 * 1024.0), (size_t)MemoryConstants.PageSize,
		WASM_MALLOC_NAME);
}

FMalloc* FWasmPlatformMemory::BaseAllocator()
{
	static FMalloc* Instance = nullptr;
	if (Instance == nullptr)
	{
		AllocatorToUse = EMemoryAllocatorToUse::Ansi;
		Instance = new FMallocAnsi();
	}
	return Instance;
}

FPlatformMemoryStats FWasmPlatformMemory::GetStats()
{
	const FPlatformMemoryConstants& MemoryConstants = FPlatformMemory::GetConstants();
	FPlatformMemoryStats MemoryStats;
	const uint64 HeapSize = emscripten_get_heap_size();
	// mimalloc has no mallinfo: the heap's size is the best measure of use
	const uint64 Used = HeapSize;
	MemoryStats.TotalPhysical = MemoryConstants.TotalPhysical;
	MemoryStats.TotalVirtual = MemoryConstants.TotalVirtual;
	MemoryStats.AvailablePhysical = MemoryConstants.TotalPhysical > Used ? MemoryConstants.TotalPhysical - Used : 0;
	MemoryStats.AvailableVirtual = MemoryStats.AvailablePhysical;
	MemoryStats.UsedPhysical = Used > 0 ? Used : HeapSize;
	MemoryStats.PeakUsedPhysical = HeapSize;
	MemoryStats.UsedVirtual = HeapSize;
	MemoryStats.PeakUsedVirtual = HeapSize;
	return MemoryStats;
}

const FPlatformMemoryConstants& FWasmPlatformMemory::GetConstants()
{
	static FPlatformMemoryConstants MemoryConstants;
	if (MemoryConstants.TotalPhysical == 0)
	{
		// The wasm heap can grow to emscripten_get_heap_max(); that is this process's "physical" memory
		const uint64 HeapMax = emscripten_get_heap_max();
		MemoryConstants.TotalPhysical = HeapMax;
		MemoryConstants.TotalVirtual = HeapMax;
		MemoryConstants.TotalPhysicalGB = uint32((HeapMax + (1ull << 30) - 1) >> 30);
		MemoryConstants.PageSize = 65536;
		MemoryConstants.OsAllocationGranularity = 65536;
		MemoryConstants.BinnedPageSize = 65536;
		MemoryConstants.BinnedAllocationGranularity = 65536;
		MemoryConstants.AddressLimit = HeapMax;
	}
	return MemoryConstants;
}

bool FWasmPlatformMemory::PageProtect(void* const Ptr, const SIZE_T Size, const bool bCanRead, const bool bCanWrite)
{
	return false;
}

void* FWasmPlatformMemory::BinnedAllocFromOS(SIZE_T Size)
{
	void* Ptr = nullptr;
	if (posix_memalign(&Ptr, 65536, Size) != 0)
	{
		return nullptr;
	}
	return Ptr;
}

void FWasmPlatformMemory::BinnedFreeToOS(void* Ptr, SIZE_T Size)
{
	free(Ptr);
}

FWasmPlatformMemory::FPlatformVirtualMemoryBlock FWasmPlatformMemory::FPlatformVirtualMemoryBlock::AllocateVirtual(size_t Size, size_t InAlignment)
{
	const size_t Alignment = FMath::Max<size_t>(InAlignment, GetVirtualSizeAlignment());
	const size_t Rounded = Align(FMath::Max<size_t>(Size, 1), Alignment);
	void* Ptr = nullptr;
	if (posix_memalign(&Ptr, Alignment, Rounded) != 0 || Ptr == nullptr)
	{
		FPlatformMemory::OnOutOfMemory(Rounded, uint32(Alignment));
	}
	return FPlatformVirtualMemoryBlock(Ptr, uint32(Rounded / GetVirtualSizeAlignment()));
}

void FWasmPlatformMemory::FPlatformVirtualMemoryBlock::FreeVirtual()
{
	if (Ptr)
	{
		free(Ptr);
		Ptr = nullptr;
		VMSizeDivVirtualSizeAlignment = 0;
	}
}
