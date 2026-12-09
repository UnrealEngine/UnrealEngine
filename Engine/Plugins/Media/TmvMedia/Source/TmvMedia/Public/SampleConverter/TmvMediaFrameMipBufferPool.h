// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "SampleConverter/TmvMediaFrameMipBufferFwd.h"
#include "Templates/SharedPointer.h"
#include "TmvMediaFrameInfo.h"
#include "UObject/NameTypes.h"

// Full definition lives in Internal/SampleConverter/TmvMediaFrameMipBuffer.h.
// The pool's public API only needs the handle (above) and a raw pointer for
// internal pool storage; the .cpp pulls in the full type.
class FTmvMediaFrameMipBuffer;

#define UE_API TMVMEDIA_API

/**
 * Tmv Frame Mip Buffer Pool.
 * 
 * This pool is held by the tmv player to allow recycling of frame buffers between decoded samples. 
 */
class FTmvMediaFrameMipBufferPool : public TSharedFromThis<FTmvMediaFrameMipBufferPool, ESPMode::ThreadSafe>
{
public:
	FTmvMediaFrameMipBufferPool() = default;

	/** InSourceName identifies the media the buffers are for (see MakeSourceName); the pool gives it to every buffer it allocates. */
	explicit FTmvMediaFrameMipBufferPool(FName InSourceName)
		: SourceName(InSourceName)
	{
	}

	/** The name identifying a media by its path: a TMV file, or the folder of a TMV image sequence. None for an empty path or one too long for a name. */
	UE_API static FName MakeSourceName(const FString& InPath);

	UE_API ~FTmvMediaFrameMipBufferPool();

	/** Acquire a buffer suitable for the given frame mip. */
	UE_API FTmvMediaFrameMipBufferHandle AcquireBuffer(const FTmvMediaFrameMipInfo& InMipInfo);

private:
	/** Either return or Add new chunk of memory to the pool based on its size. */
	void ReleaseBuffer(SIZE_T InAllocSize, FTmvMediaFrameMipBuffer* InBuffer);

	// Non-copyable
	FTmvMediaFrameMipBufferPool(const FTmvMediaFrameMipBufferPool&) = delete;
	FTmvMediaFrameMipBufferPool& operator=(const FTmvMediaFrameMipBufferPool&) = delete;

private:
	/** A critical section used for memory allocation and pool management. */
	FCriticalSection MemoryPoolCriticalSection;

	/** Memory pool from where we are allowed to take buffers. */
	TMultiMap<SIZE_T, FTmvMediaFrameMipBuffer*> MemoryPool;

	FName SourceName;
};

#undef UE_API