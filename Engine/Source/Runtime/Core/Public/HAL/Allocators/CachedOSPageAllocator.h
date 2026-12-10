// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/OutputDevice.h"
#include "HAL/PlatformMemory.h"
#include "Async/UniqueLock.h"
#include "HAL/PlatformMutex.h"
#include "HAL/MallocBinnedCommon.h"

// Aged large-alloc cache: cached blocks idle longer than GCachedOSPageAllocatorTrimTime are returned to the OS on Trim (<=0 = off).
#ifndef UE_DEFAULT_GCachedOSPageAllocatorTrimTime
#	define UE_DEFAULT_GCachedOSPageAllocatorTrimTime -1
#endif

#if UE_MBC_ALLOW_RUNTIME_TWEAKING
extern CORE_API float GCachedOSPageAllocatorTrimTime;
#else
#	define GCachedOSPageAllocatorTrimTime UE_DEFAULT_GCachedOSPageAllocatorTrimTime
#endif

struct FCachedOSPageAllocator
{
protected:
	struct FFreePageBlock
	{
		void*  Ptr = nullptr;
		SIZE_T ByteSize = 0;
		float  LastUsedTime = 0.0f;
	};

	void* AllocateImpl(SIZE_T Size, uint32 CachedByteLimit, FFreePageBlock* First, FFreePageBlock* Last, uint32& FreedPageBlocksNum, SIZE_T& CachedTotal, UE::TDynamicUniqueLock<UE::FPlatformRecursiveMutex>* CallerLock);
	void FreeImpl(void* Ptr, SIZE_T Size, uint32 NumCacheBlocks, uint32 CachedByteLimit, FFreePageBlock* First, uint32& FreedPageBlocksNum, SIZE_T& CachedTotal, UE::TDynamicUniqueLock<UE::FPlatformRecursiveMutex>* CallerLock, bool ThreadIsTimeCritical);
	void FreeAllImpl(FFreePageBlock* First, uint32& FreedPageBlocksNum, SIZE_T& CachedTotal);
	void TrimOldBlocksImpl(FFreePageBlock* First, uint32& FreedPageBlocksNum, SIZE_T& CachedTotal);

	static bool IsOSAllocation(SIZE_T Size, uint32 CachedByteLimit)
	{
		return (FPlatformMemory::BinnedPlatformHasMemoryPoolForThisSize(Size) || Size > CachedByteLimit / 4);
	}
};

template <uint32 NumCacheBlocks, uint32 CachedByteLimit>
struct TCachedOSPageAllocator : private FCachedOSPageAllocator
{
	TCachedOSPageAllocator()
		: CachedTotal(0)
		, FreedPageBlocksNum(0)
	{
	}

	UE_FORCEINLINE_HINT void* Allocate(SIZE_T Size, uint32 AllocationHint = 0, UE::TDynamicUniqueLock<UE::FPlatformRecursiveMutex>* CallerLock = nullptr)
	{
		return AllocateImpl(Size, CachedByteLimit, FreedPageBlocks, FreedPageBlocks + FreedPageBlocksNum, FreedPageBlocksNum, CachedTotal, CallerLock);
	}

	void Free(void* Ptr, SIZE_T Size, UE::TDynamicUniqueLock<UE::FPlatformRecursiveMutex>* CallerLock = nullptr, bool ThreadIsTimeCritical = false)
	{
		return FreeImpl(Ptr, Size, ThreadIsTimeCritical ? NumCacheBlocks*2 : NumCacheBlocks, CachedByteLimit, FreedPageBlocks, FreedPageBlocksNum, CachedTotal, CallerLock, ThreadIsTimeCritical);
	}

	void FreeAll()
	{
		return FreeAllImpl(FreedPageBlocks, FreedPageBlocksNum, CachedTotal);
	}

	void TrimOldBlocks()
	{
		TrimOldBlocksImpl(FreedPageBlocks, FreedPageBlocksNum, CachedTotal);
	}

	// Refresh cached os allocator if needed. Does nothing for this implementation
	void Refresh()
	{
	}

	void UpdateStats()
	{
	}

	uint64 GetCachedFreeTotal() const
	{
		return CachedTotal;
	}

	uint64 GetCachedImmediatelyFreeable() const
	{
		return GetCachedFreeTotal();
	}

	bool IsOSAllocation(SIZE_T Size)
	{
		return FCachedOSPageAllocator::IsOSAllocation(Size, CachedByteLimit);
	}

	void DumpAllocatorStats(class FOutputDevice& Ar)
	{
		Ar.Logf(TEXT("CachedOSPageAllocator = %fkb"), (double)GetCachedFreeTotal() / 1024.0);
	}

private:
	FFreePageBlock FreedPageBlocks[NumCacheBlocks*2];
	SIZE_T         CachedTotal;
	uint32         FreedPageBlocksNum;
};

