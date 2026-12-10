// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


/*=============================================================================================
	ApplePlatformMemory.h: Apple platform memory functions common across all Apple OSes
==============================================================================================*/

#pragma once
#include "GenericPlatform/GenericPlatformMemory.h"
#include "Templates/FunctionFwd.h"

struct vm_region_submap_info_64;

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8
#include <libkern/OSAtomic.h>
#include <Foundation/NSObject.h>

#include <mach/mach.h>
#endif // UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8

// Support for passing LLM alloc data to XCode Instruments.
// Use USE_APPLE_SUPPORT_INSTRUMENTED_ALLOCS to enable it.
// As APPLE_SUPPORT_INSTRUMENTED_ALLOCS define only enables the LLM API, because changes to this header trigger wide recompilation.
#ifndef APPLE_SUPPORT_INSTRUMENTED_ALLOCS
	#define APPLE_SUPPORT_INSTRUMENTED_ALLOCS (!UE_BUILD_SHIPPING)
#endif // APPLE_SUPPORT_INSTRUMENTED_ALLOCS


/**
 *	Max implementation of the FGenericPlatformMemoryStats.
 */
struct FPlatformMemoryStats : public FGenericPlatformMemoryStats
{
	FPlatformMemoryStats()
		: FGenericPlatformMemoryStats()
		, MemoryPressureStatus(EMemoryPressureStatus::Unknown)
	{}
	
	EMemoryPressureStatus GetMemoryPressureStatus() const
	{
		if (MemoryPressureStatus == EMemoryPressureStatus::Unknown)
		{
			// if platform doesn't make use of MemoryPressureStatus, use default implementation
			return FGenericPlatformMemoryStats::GetMemoryPressureStatus();
		}
		else
		{
			return MemoryPressureStatus;
		}
	}
	
	EMemoryPressureStatus MemoryPressureStatus;
};

/**
 * Common Apple platform memory functions.
 */
struct FApplePlatformMemory : public FGenericPlatformMemory
{
	//~ Begin FGenericPlatformMemory Interface
	static CORE_API void Init();
	static CORE_API FPlatformMemoryStats GetStats();
	static CORE_API uint64 GetMemoryUsedFast();
	static CORE_API const FPlatformMemoryConstants& GetConstants();
	static CORE_API FMalloc* BaseAllocator();
	static CORE_API bool PageProtect(void* const Ptr, const SIZE_T Size, const bool bCanRead, const bool bCanWrite);
	static CORE_API void* BinnedAllocFromOS(SIZE_T Size);
	static CORE_API void BinnedFreeToOS(void* Ptr, SIZE_T Size);
	static CORE_API bool PtrIsOSMalloc( void* Ptr);
	static CORE_API bool PtrIsFromNanoMalloc( void* Ptr);
	static CORE_API bool IsNanoMallocAvailable();
	static CORE_API void NanoMallocInit();
	static CORE_API void MiMallocInit();
	UE_DEPRECATED(5.8, "This doesn't belong in a public interface")
	inline void SetAllocatorToUse() {}

	class FPlatformVirtualMemoryBlock : public FBasicVirtualMemoryBlock
	{
	public:

		FPlatformVirtualMemoryBlock()
		{
		}

		FPlatformVirtualMemoryBlock(void *InPtr, uint32 InVMSizeDivVirtualSizeAlignment)
			: FBasicVirtualMemoryBlock(InPtr, InVMSizeDivVirtualSizeAlignment)
		{
		}
		FPlatformVirtualMemoryBlock(const FPlatformVirtualMemoryBlock& Other) = default;
		FPlatformVirtualMemoryBlock& operator=(const FPlatformVirtualMemoryBlock& Other) = default;

		CORE_API void Commit(size_t InOffset, size_t InSize);
		CORE_API void Decommit(size_t InOffset, size_t InSize);
		CORE_API void FreeVirtual();

		UE_FORCEINLINE_HINT void CommitByPtr(void *InPtr, size_t InSize)
		{
			Commit(size_t(((uint8*)InPtr) - ((uint8*)Ptr)), InSize);
		}

		UE_FORCEINLINE_HINT void DecommitByPtr(void *InPtr, size_t InSize)
		{
			Decommit(size_t(((uint8*)InPtr) - ((uint8*)Ptr)), InSize);
		}

		UE_FORCEINLINE_HINT void Commit()
		{
			Commit(0, GetActualSize());
		}

		UE_FORCEINLINE_HINT void Decommit()
		{
			Decommit(0, GetActualSize());
		}

		UE_FORCEINLINE_HINT size_t GetActualSize() const
		{
			return VMSizeDivVirtualSizeAlignment * GetVirtualSizeAlignment();
		}

		static CORE_API FPlatformVirtualMemoryBlock AllocateVirtual(size_t Size, size_t InAlignment = FPlatformVirtualMemoryBlock::GetVirtualSizeAlignment());
		static CORE_API size_t GetCommitAlignment();
		static CORE_API size_t GetVirtualSizeAlignment();
	};

    static CORE_API bool GetLLMAllocFunctions(void* _Nonnull (* _Nonnull &OutAllocFunction)(size_t), void(* _Nonnull &OutFreeFunction)(void*, size_t), int32& OutAlignment);
	/**
	 * Calls Visitor for each VM region of the process in address order. With bRecurseSubmaps the mappings inside submaps
	 * (e.g. the shared cache) are visited instead of the submap itself. Returns false if the walk failed before the end.
	 */
	static CORE_API bool ForEachVMRegion(bool bRecurseSubmaps, TFunctionRef<void(uint64 Address, uint64 Size, const vm_region_submap_info_64& Info)> Visitor);
	/** See FGenericPlatformMemory::GetLLMNonResidentBytes; true on mobile with LLM. */
	static CORE_API bool GetLLMNonResidentBytes(FLLMResidencyQuery& Query);
	static CORE_API void UpdateCustomLLMTags();
	static CORE_API bool IsSystemMallocTrackedByLLM();
#if APPLE_SUPPORT_INSTRUMENTED_ALLOCS
	static CORE_API void OnLowLevelMemory_Alloc(void const* Pointer, uint64 Size, uint64 Tag);
	static CORE_API void OnLowLevelMemory_Free(void const* Pointer, uint64 Size, uint64 Tag);
#endif // APPLE_SUPPORT_INSTRUMENTED_ALLOCS
    //~ End FGenericPlatformMemory Interface
	
	/** Setup the current default CFAllocator to use our malloc functions. */
	static CORE_API void ConfigureDefaultCFAllocator(void);

	static CORE_API bool CanOverallocateVirtualMemory();
	
#ifndef _MACH_VM_TYPES_H_
	typedef unsigned long vm_address_t;
#endif
	
	static CORE_API vm_address_t NanoRegionStart;
	static CORE_API vm_address_t NanoRegionEnd;
};
