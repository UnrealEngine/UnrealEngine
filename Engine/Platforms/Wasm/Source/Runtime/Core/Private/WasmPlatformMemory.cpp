// Copyright Epic Games, Inc. All Rights Reserved.
// Memory on Wasm.

#include "WasmPlatformMemory.h"
#include "HAL/MallocAnsi.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AssertionMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/AlignmentTemplates.h"
#include "HAL/IConsoleManager.h"
#include <atomic>
#include <emscripten/em_asm.h>
#include <emscripten/emmalloc.h>
#include <emscripten/heap.h>
#include <malloc.h>
#include <stdlib.h>
#include <unistd.h>

// The link's malloc (-sMALLOC, WasmTargetRules.WasmMalloc), a string literal from the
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

namespace UE::Wasm::Memory::Private
{
	constexpr bool NamesEqual(const char* A, const char* B)
	{
		while (*A && *A == *B)
		{
			++A;
			++B;
		}
		return *A == *B;
	}

	// emmalloc (the default) keeps its regions in a few root blocks and its free regions in bucket lists, so what it hands out
	// now is the claimed size minus the free lists, without walking every allocation (mallinfo walks them all)
	constexpr bool bAllocatorHasCounters = NamesEqual(WASM_MALLOC_NAME, "emmalloc");

	struct FAllocatorBytes
	{
		uint64 InUse = 0;		// payload and headers of live allocations
		uint64 Claimed = 0;		// what the allocator took from the heap (it never gives it back)
		bool bKnown = false;
	};

	// A template, so the emmalloc calls are compiled only when the link uses emmalloc
	template <bool bHasCounters = bAllocatorHasCounters>
	FAllocatorBytes GetAllocatorBytes()
	{
		FAllocatorBytes Bytes;
		if constexpr (bHasCounters)
		{
			// Each call takes the allocator's lock on its own, so another thread may grow the heap between them. The claimed
			// size only grows: when it reads the same before and after the free lists, the free figure belongs to that size.
			// When every attempt overlaps a growth, the claimed size read after the free lists is at least the size they were
			// walked at, so in use comes out as an upper bound, never under the true figure
			for (int32 Attempt = 0; Attempt < 4; ++Attempt)
			{
				const uint64 ClaimedBefore = emmalloc_dynamic_heap_size();
				const uint64 Free = emmalloc_free_dynamic_memory();
				Bytes.Claimed = emmalloc_dynamic_heap_size();
				Bytes.InUse = Bytes.Claimed > Free ? Bytes.Claimed - Free : 0;
				if (Bytes.Claimed == ClaimedBefore)
				{
					break;
				}
			}
			Bytes.bKnown = true;
		}
		return Bytes;
	}

	std::atomic<uint64> GPeakInUse{0};

	/** The module runs in the fixed memory the page gave it (initial = maximum, of any size), so the heap is its full size from
	 *  the start and claimed memory is measured from sbrk's top (set once, by GetConstants) */
	bool GHeapIsFixed = false;

	uint64 NotePeak(uint64 InUse)
	{
		uint64 Peak = GPeakInUse.load(std::memory_order_relaxed);
		while (InUse > Peak && !GPeakInUse.compare_exchange_weak(Peak, InUse, std::memory_order_relaxed))
		{
		}
		return FMath::Max(Peak, InUse);
	}

	void LogMemoryStats()
	{
		constexpr double MB = 1024.0 * 1024.0;
		const FAllocatorBytes Bytes = GetAllocatorBytes();
		const uint64 Peak = Bytes.bKnown ? NotePeak(Bytes.InUse) : 0;
		// sbrk's top: static data, the main thread's stack and everything the allocator claimed; the rest of the heap is unused
		const uint64 Top = uint64(UPTRINT(sbrk(0)));
		UE_LOGF(LogMemory, Display, "WASM_MEMORY heap %.1f MB, top %.1f MB, allocator %s claimed %.1f MB, in use %.1f MB (peak seen %.1f MB), maximum %.1f MB",
			double(emscripten_get_heap_size()) / MB, double(Top) / MB, WASM_MALLOC_NAME, double(Bytes.Claimed) / MB, double(Bytes.InUse) / MB,
			double(Peak) / MB, double(FPlatformMemory::GetConstants().TotalPhysical) / MB);
	}

	FAutoConsoleCommand GMemoryStatsCommand(TEXT("wasm.MemoryStats"),
		TEXT("Logs the wasm heap: its size, sbrk's top, and what the allocator claimed and has in use (WASM_MEMORY line)"),
		FConsoleCommandDelegate::CreateStatic(&LogMemoryStats));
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
	// What the module has claimed: the heap's size (the linear memory only grows, so it is also its peak), or sbrk's top in a
	// page-fixed memory (GetConstants), which is its full size from the start. Used (physical) is what the allocator has in use
	// when it can tell cheaply (emmalloc), else the claimed size; available is measured from the claimed size, as before. In a
	// page-fixed memory with emmalloc (the default allocator) its free blocks below sbrk's top count as available too: it reuses
	// them and the heap cannot grow. Another allocator's free blocks stay counted as claimed (it cannot tell them cheaply)
	// (the allocator's figures first: sbrk's top only grows, so a top read after them covers every block they counted, and a
	// growth in between makes the occupied figure an upper bound, never under the true one)
	const UE::Wasm::Memory::Private::FAllocatorBytes Bytes = UE::Wasm::Memory::Private::GetAllocatorBytes();
	const uint64 HeapSize = UE::Wasm::Memory::Private::GHeapIsFixed ? uint64(UPTRINT(sbrk(0))) : emscripten_get_heap_size();
	MemoryStats.TotalPhysical = MemoryConstants.TotalPhysical;
	MemoryStats.TotalVirtual = MemoryConstants.TotalVirtual;
	uint64 Occupied = HeapSize;
	if (UE::Wasm::Memory::Private::GHeapIsFixed && Bytes.bKnown)
	{
		const uint64 Free = Bytes.Claimed - Bytes.InUse;
		Occupied = HeapSize > Free ? HeapSize - Free : 0;
	}
	MemoryStats.AvailablePhysical = MemoryConstants.TotalPhysical > Occupied ? MemoryConstants.TotalPhysical - Occupied : 0;
	MemoryStats.AvailableVirtual = MemoryStats.AvailablePhysical;
	MemoryStats.UsedPhysical = Bytes.bKnown ? Bytes.InUse : HeapSize;
	MemoryStats.PeakUsedPhysical = Bytes.bKnown ? UE::Wasm::Memory::Private::NotePeak(Bytes.InUse) : HeapSize;
	MemoryStats.UsedVirtual = HeapSize;
	MemoryStats.PeakUsedVirtual = HeapSize;
	return MemoryStats;
}

uint64 FWasmPlatformMemory::GetMemoryUsedFast()
{
	// Static data, the browser main thread's stack and everything the allocator has claimed, without a lock or a free-list
	// walk (see the declaration). Unlike the heap's size, it moves with every claim in a growable memory too
	return uint64(UPTRINT(sbrk(0)));
}

const FPlatformMemoryConstants& FWasmPlatformMemory::GetConstants()
{
	// Built once, on the first call (during Core's static initialization)
	static const FPlatformMemoryConstants MemoryConstants = []()
	{
		FPlatformMemoryConstants Constants;
		// The wasm heap can grow to emscripten_get_heap_max(); that is this process's "physical" memory. A page's device profile
		// can give the module a fixed memory instead (wasm-profile.js: initial = maximum), which caps it lower: the link-time
		// maximum would have the engine plan for memory it can never allocate. The page records the fixed size on the Module
		// with the memory; it counts only while that memory is the one in use and the heap is exactly that size (a fixed
		// memory never grows). Only that page property is read: in an ASSERTIONS link Module.wasmMemory is a getter that aborts
		uint64 HeapMax = emscripten_get_heap_max();
		const double FixedPages = MAIN_THREAD_EM_ASM_DOUBLE({
			var Fixed = Module['ueFixedMemory'];
			// (bracket names: a closure pass keeps them)
			return (Fixed && Fixed['memory'] === wasmMemory && Number.isInteger(Fixed['pages']) && Fixed['pages'] >= 1) ? Fixed['pages'] : 0;
		});
		const double FixedBytes = FixedPages * 65536.0;
		if (FixedPages >= 1.0 && FixedBytes == double(emscripten_get_heap_size()))
		{
			// what is left is measured from sbrk's top (GetStats), whatever the memory's size; the cap applies when it is lower
			UE::Wasm::Memory::Private::GHeapIsFixed = true;
			HeapMax = FMath::Min<uint64>(HeapMax, uint64(FixedBytes));
		}
		Constants.TotalPhysical = HeapMax;
		Constants.TotalVirtual = HeapMax;
		Constants.TotalPhysicalGB = uint32((HeapMax + (1ull << 30) - 1) >> 30);
		Constants.PageSize = 65536;
		Constants.OsAllocationGranularity = 65536;
		Constants.BinnedPageSize = 65536;
		Constants.BinnedAllocationGranularity = 65536;
		Constants.AddressLimit = HeapMax;
		return Constants;
	}();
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
