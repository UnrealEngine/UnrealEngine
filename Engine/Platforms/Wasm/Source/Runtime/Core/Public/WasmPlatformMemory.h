// Copyright Epic Games, Inc. All Rights Reserved.
// Memory on Wasm. FMallocAnsi over the link's malloc (emmalloc by default); stats from the wasm heap: its ceiling (the link's
// maximum, or a smaller page-fixed memory) and what the module has claimed (the heap's size, or sbrk's top in a page-fixed
// memory); no virtual memory (BinnedAllocFromOS is an aligned malloc, so the binned allocators are not used).

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformMemory.h"

struct FPlatformMemoryStats : public FGenericPlatformMemoryStats
{
};

struct FWasmPlatformMemory : public FGenericPlatformMemory
{
	static CORE_API void Init();
	static CORE_API class FMalloc* BaseAllocator();
	static CORE_API FPlatformMemoryStats GetStats();
	static CORE_API const FPlatformMemoryConstants& GetConstants();
	static CORE_API bool PageProtect(void* const Ptr, const SIZE_T Size, const bool bCanRead, const bool bCanWrite);
	static CORE_API void* BinnedAllocFromOS(SIZE_T Size);
	static CORE_API void BinnedFreeToOS(void* Ptr, SIZE_T Size);

	/**
	 * WebAssembly has no virtual memory: a "reservation" is one aligned malloc of the whole size, and commit and decommit do
	 * nothing. Only the few users that need the type unconditionally (FVirtualStackAllocator) see it:
	 * PLATFORM_HAS_FPlatformVirtualMemoryBlock stays 0, so the binned and linear allocators use their malloc fallbacks.
	 */
	class FPlatformVirtualMemoryBlock : public FBasicVirtualMemoryBlock
	{
	public:
		FPlatformVirtualMemoryBlock() {}
		FPlatformVirtualMemoryBlock(void* InPtr, uint32 InVMSizeDivVirtualSizeAlignment)
			: FBasicVirtualMemoryBlock(InPtr, InVMSizeDivVirtualSizeAlignment)
		{
		}
		FPlatformVirtualMemoryBlock(const FPlatformVirtualMemoryBlock& Other) = default;
		FPlatformVirtualMemoryBlock& operator=(const FPlatformVirtualMemoryBlock& Other) = default;

		void Commit(size_t InOffset, size_t InSize) {}
		void Decommit(size_t InOffset, size_t InSize) {}
		CORE_API void FreeVirtual();
		void CommitByPtr(void* InPtr, size_t InSize) {}
		void DecommitByPtr(void* InPtr, size_t InSize) {}
		void Commit() {}
		void Decommit() {}
		size_t GetActualSize() const { return size_t(VMSizeDivVirtualSizeAlignment) * GetVirtualSizeAlignment(); }

		static CORE_API FPlatformVirtualMemoryBlock AllocateVirtual(size_t Size, size_t InAlignment = FPlatformVirtualMemoryBlock::GetVirtualSizeAlignment());
		static size_t GetCommitAlignment() { return 65536; }
		static size_t GetVirtualSizeAlignment() { return 65536; }
	};
};

typedef FWasmPlatformMemory FPlatformMemory;
