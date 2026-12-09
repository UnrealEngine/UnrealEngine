// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalTempAllocator.h: Public Metal RHI temporary heap allocator definitions.
=============================================================================*/

#pragma once

#include "MetalRHI.h"
#include "MetalBuffer.h"
#import "MetalThirdParty.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Stats/Stats.h"

class FMetalCommandBuffer;
class FMetalDevice;

/**
 * Single frame allocation returned from AllocateTransient
 */
struct FMetalTransientAllocation
{
	MTL::Buffer* Buffer = nullptr;
	uint8_t* Contents = nullptr;
	uint64_t GPUAddress = 0;
	uint32_t Offset = 0;
	uint32_t Length = 0;

	bool IsValid() const
	{
		return Buffer != nullptr;
	}
};

/*
   Simple Temporary allocator that allocates from heaps
 */
class FMetalTempAllocator : public IMetalBufferAllocator
{
public:
	FMetalTempAllocator(FMetalDevice& InDevice, uint32_t InMinAllocationSize, uint32_t InTargetAllocationLimit, uint32_t InAlignment);

	FMetalBufferPtr Allocate(const uint32_t Size);
	FMetalTransientAllocation AllocateTransient(const uint32_t Size);

	void Cleanup();
    
	virtual void ReleaseBuffer(FMetalBuffer*) override {}
	
private:
	struct FTempBufferInfo
	{
		FMetalBufferPtr Buffer;
		uint32_t Offset = 0;
		uint32_t Size = 0;

		uint64_t BaseGPUAddress = 0;
		uint8_t* BaseContents = nullptr;

		uint32_t BaseOffset = 0;
	};

	FMetalDevice& Device;
	TArray<FTempBufferInfo> Buffers;
	
	UE::FMutex AllocatorLock;
	
	TStatId TotalAllocationStat;
	
	uint32_t TotalAllocated = 0;
	uint32_t MinAllocationSize = 0;
	uint32_t TargetAllocationLimit = 0;
	uint32_t Alignment;
};

