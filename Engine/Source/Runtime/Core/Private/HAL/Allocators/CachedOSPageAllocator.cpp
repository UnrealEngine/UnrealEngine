// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/Allocators/CachedOSPageAllocator.h"
#include "CoreGlobals.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Misc/ScopeExit.h"
#include "HAL/PlatformTime.h"
#include "HAL/IConsoleManager.h"

#if UE_MBC_ALLOW_RUNTIME_TWEAKING
float GCachedOSPageAllocatorTrimTime = UE_DEFAULT_GCachedOSPageAllocatorTrimTime;
static FAutoConsoleVariableRef GCachedOSPageAllocatorTrimTimeCVar(
	TEXT("CachedOSPageAllocator.TrimTime"),
	GCachedOSPageAllocatorTrimTime,
	TEXT("Idle seconds before a cached large OS page block is returned to the OS on Trim; <= 0 disables aging.")
);
#endif

void* FCachedOSPageAllocator::AllocateImpl(SIZE_T Size, uint32 CachedByteLimit, FFreePageBlock* First, FFreePageBlock* Last, uint32& FreedPageBlocksNum, SIZE_T& CachedTotal, UE::TDynamicUniqueLock<UE::FPlatformRecursiveMutex>* CallerLock)
{
	if (!IsOSAllocation(Size, CachedByteLimit))
	{
		if (First != Last)
		{
			FFreePageBlock* Found = nullptr;

			for (FFreePageBlock* Block = First; Block != Last; ++Block)
			{
				// look for exact matches first, these are aligned to the page size, so it should be quite common to hit these on small pages sizes
				if (Block->ByteSize == Size)
				{
					Found = Block;
					break;
				}
			}

			/* This is dubious - it results in larger block than Size bytes being returned, with no way for the client code to know the proper size
			if (!Found)
			{
				SIZE_T SizeTimes4 = Size * 4;

				for (FFreePageBlock* Block = First; Block != Last; ++Block)
				{
					// is it possible (and worth i.e. <25% overhead) to use this block
					if (Block->ByteSize >= Size && Block->ByteSize * 3 <= SizeTimes4)
					{
						Found = Block;
						break;
					}
				}
			}
			*/

			if (Found)
			{
				void* Result = Found->Ptr;
				UE_CLOGF(!Result, LogMemory, Fatal, "OS memory allocation cache has been corrupted!");
				CachedTotal -= Found->ByteSize;
				if (Found + 1 != Last)
				{
					FMemory::Memmove(Found, Found + 1, sizeof(FFreePageBlock) * ((Last - Found) - 1));
				}
				--FreedPageBlocksNum;
				return Result;
			}

			{
#if UE_ALLOW_OSMEMORYLOCKFREE
				if (CallerLock) { CallerLock->Unlock(); }
				ON_SCOPE_EXIT { if (CallerLock) { CallerLock->Lock(); } };
#endif
				LLM_PLATFORM_SCOPE(ELLMTag::FMalloc);
				void* Ptr = FPlatformMemory::BinnedAllocFromOS(Size);
				if (Ptr)
				{
					return Ptr;
				}
			}

			// Are we holding on to much mem? Release it all.
			for (FFreePageBlock* Block = First; Block != Last; ++Block)
			{
				FPlatformMemory::BinnedFreeToOS(Block->Ptr, Block->ByteSize);
				Block->Ptr = nullptr;
				Block->ByteSize = 0;
			}
			FreedPageBlocksNum = 0;
			CachedTotal = 0;
		}
	}

	void* Ret = nullptr;
	{
#if UE_ALLOW_OSMEMORYLOCKFREE
		if (CallerLock) { CallerLock->Unlock(); }
		ON_SCOPE_EXIT { if (CallerLock) { CallerLock->Lock(); } };
#endif
		LLM_PLATFORM_SCOPE(ELLMTag::FMalloc);
		Ret = FPlatformMemory::BinnedAllocFromOS(Size);
	}
	return Ret;
}

void FCachedOSPageAllocator::FreeImpl(void* Ptr, SIZE_T Size, uint32 NumCacheBlocks, uint32 CachedByteLimit, FFreePageBlock* First, uint32& FreedPageBlocksNum, SIZE_T& CachedTotal, UE::TDynamicUniqueLock<UE::FPlatformRecursiveMutex>* CallerLock, bool ThreadIsTimeCritical)
{
	if (IsOSAllocation(Size, CachedByteLimit))
	{
#if UE_ALLOW_OSMEMORYLOCKFREE
		if (CallerLock) { CallerLock->Unlock(); }
		ON_SCOPE_EXIT { if (CallerLock) { CallerLock->Lock(); } };
#endif
		FPlatformMemory::BinnedFreeToOS(Ptr, Size);
		return;
	}

	while (FreedPageBlocksNum && (FreedPageBlocksNum >= NumCacheBlocks || CachedTotal + Size > CachedByteLimit))
	{
		//Remove the oldest one
		void* FreePtr = First->Ptr;
		SIZE_T FreeSize = First->ByteSize;
		CachedTotal -= FreeSize;
		FreedPageBlocksNum--;
		if (FreedPageBlocksNum)
		{
			FMemory::Memmove(First, First + 1, sizeof(FFreePageBlock) * FreedPageBlocksNum);
		}
		{
#if UE_ALLOW_OSMEMORYLOCKFREE
			if (CallerLock) { CallerLock->Unlock(); }
			ON_SCOPE_EXIT { if (CallerLock) { CallerLock->Lock(); } };
#endif
			FPlatformMemory::BinnedFreeToOS(FreePtr, FreeSize);
		}
	}

	First[FreedPageBlocksNum].Ptr      = Ptr;
	First[FreedPageBlocksNum].ByteSize = Size;
	First[FreedPageBlocksNum].LastUsedTime = (float)FPlatformTime::Seconds();

	CachedTotal += Size;
	++FreedPageBlocksNum;
}

void FCachedOSPageAllocator::FreeAllImpl(FFreePageBlock* First, uint32& FreedPageBlocksNum, SIZE_T& CachedTotal)
{
	while (FreedPageBlocksNum)
	{
		//Remove the oldest one
		void* FreePtr = First->Ptr;
		SIZE_T FreeSize = First->ByteSize;
		CachedTotal -= FreeSize;
		FreedPageBlocksNum--;
		if (FreedPageBlocksNum)
		{
			FMemory::Memmove(First, First + 1, sizeof(FFreePageBlock)* FreedPageBlocksNum);
		}
		FPlatformMemory::BinnedFreeToOS(FreePtr, FreeSize);
	}
}

void FCachedOSPageAllocator::TrimOldBlocksImpl(FFreePageBlock* First, uint32& FreedPageBlocksNum, SIZE_T& CachedTotal)
{
	const double IdleThresholdSeconds = GCachedOSPageAllocatorTrimTime;
	if (IdleThresholdSeconds <= 0.0f) return;

	const double NowSeconds = FPlatformTime::Seconds();

	// Remove-if compaction: keep blocks used within the idle window (preserving order), return aged-out ones to the OS.
	uint32 WriteIdx = 0;
	for (uint32 ReadIdx = 0; ReadIdx < FreedPageBlocksNum; ++ReadIdx)
	{
		FFreePageBlock& Block = First[ReadIdx];
		if ((NowSeconds - Block.LastUsedTime) > IdleThresholdSeconds)
		{
			CachedTotal -= Block.ByteSize;
			FPlatformMemory::BinnedFreeToOS(Block.Ptr, Block.ByteSize);
		}
		else
		{
			if (WriteIdx != ReadIdx)
			{
				First[WriteIdx] = Block;
			}
			++WriteIdx;
		}
	}
	FreedPageBlocksNum = WriteIdx;
}
