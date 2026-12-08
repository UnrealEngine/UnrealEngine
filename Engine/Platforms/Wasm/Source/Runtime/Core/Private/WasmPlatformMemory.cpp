// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	WasmPlatformMemory.cpp: Wasm platform memory functions
=============================================================================*/

#include "WasmPlatformMemory.h"
#include "HAL/MallocBinned.h"
#include "HAL/MallocAnsi.h"
#include "Misc/CoreStats.h"
#include "CoreGlobals.h"

#include "emscripten/console.h"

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
	// @todo
	FPlatformMemoryStats MemoryStats;
	return MemoryStats;
}


FMalloc* FWasmPlatformMemory::BaseAllocator()
{
	return new FMallocAnsi();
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
	InSize = Align(InSize, GetVirtualSizeAlignment());
	// TEMP: returning nullptr will force malloc usage everywhere. 
	FPlatformVirtualMemoryBlock Result;
	Result.VMSizeDivVirtualSizeAlignment = InSize / GetVirtualSizeAlignment();
	Result.Ptr = nullptr;
	return Result;

	//size_t Alignment = FMath::Max(InAlignment, GetVirtualSizeAlignment());
	//check(Alignment <= GetVirtualSizeAlignment());

	////unimplemented(); 
	////Result.Ptr = mmap(nullptr, Result.GetActualSize(), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
	////if (!LIKELY(Result.Ptr != MAP_FAILED))
	//{
	//	//FPlatformMemory::OnOutOfMemory(Result.GetActualSize(), InAlignment);
	//}
	//check(Result.Ptr && IsAligned(Result.Ptr, Alignment));
	//return Result;
}



void FWasmPlatformMemory::FPlatformVirtualMemoryBlock::FreeVirtual()
{
	if (Ptr)
	{
		check(GetActualSize() > 0);
		unimplemented();
//		if (munmap(Ptr, GetActualSize()) != 0)
		{
			// we can ran out of VMAs here
			FPlatformMemory::OnOutOfMemory(GetActualSize(), 0);
			// unreachable
		}
		Ptr = nullptr;
		VMSizeDivVirtualSizeAlignment = 0;
	}
}

void FWasmPlatformMemory::FPlatformVirtualMemoryBlock::Commit(size_t InOffset, size_t InSize)
{
	// TODO
}
