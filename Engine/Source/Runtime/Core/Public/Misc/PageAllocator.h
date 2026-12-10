// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/LockFreeFixedSizeAllocator.h"
#include "HAL/MemoryBase.h"
#include "HAL/Platform.h"
#include "HAL/ThreadSafeCounter.h"
#include "Math/NumericLimits.h"
#include "Misc/Build.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/NoopCounter.h"

class FPageAllocator
{
public:
	enum
	{
		PageSize = 64 * 1024,
		SmallPageSize = 1024-16 // allow a little extra space for allocator headers, etc
	};
#if UE_BUILD_SHIPPING
	typedef TLockFreeFixedSizeAllocator<PageSize, PLATFORM_CACHE_LINE_SIZE, FNoopCounter> TPageAllocator;
#else
	typedef TLockFreeFixedSizeAllocator<PageSize, PLATFORM_CACHE_LINE_SIZE, FThreadSafeCounter> TPageAllocator;
#endif

	static CORE_API FPageAllocator& Get();

	CORE_API void* Alloc(int32 Alignment = MIN_ALIGNMENT);
	CORE_API void Free(void* Mem);
	CORE_API void* AllocSmall();
	CORE_API void FreeSmall(void* Mem);
	CORE_API uint64 BytesUsed();
	CORE_API uint64 BytesFree();
	CORE_API void LatchProtectedMode();
private:
	FPageAllocator() = default;

#if STATS
	void UpdateStats();
#endif
	TPageAllocator TheAllocator;
};
