// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MetalTempAllocator.cpp: Metal RHI temporary heap allocator implementation.
=============================================================================*/

#include "MetalTempAllocator.h"
#include "MetalDevice.h"
#include "MetalRHIPrivate.h"
#include "MetalDynamicRHI.h"
#include "MetalProfiler.h"

FMetalTempAllocator::FMetalTempAllocator(FMetalDevice& InDevice, uint32_t InMinAllocationSize, uint32_t InTargetAllocationLimit, uint32_t InAlignment)
    : Device(InDevice),
	MinAllocationSize(InMinAllocationSize),
	TargetAllocationLimit(InTargetAllocationLimit),
	Alignment(InAlignment)
{
	TotalAllocationStat = GET_STATID(STAT_MetalTempAllocatorAllocatedMemory);
}

FMetalBufferPtr FMetalTempAllocator::Allocate(const uint32_t Size)
{
    FScopeLock lock(&AllocatorLock);

	uint32 AlignedSize = Align(Size, Alignment);
	
	FTempBufferInfo* TempBuffer = nullptr;
	for(int32 Index = Buffers.Num() - 1; Index >= 0; --Index)
	{
		if(Buffers[Index].Size - Buffers[Index].Offset >= AlignedSize)
		{
			TempBuffer = &Buffers[Index];
			break;
		}
	}
	
	if(TempBuffer == nullptr)
	{
		uint32_t BufferSize = FMath::Max((uint32_t)MinAllocationSize, AlignedSize);
		TempBuffer = &Buffers.AddDefaulted_GetRef();
								  
		TotalAllocated += BufferSize;
		INC_MEMORY_STAT_BY_FName(TotalAllocationStat.GetName(), BufferSize);
		
		
		TempBuffer->Size = BufferSize;
		TempBuffer->Buffer = Device.CreatePooledBuffer(FMetalPooledBufferArgs(&Device,
																			BufferSize,
																			BUF_Static,
																			MTL::StorageModeShared));
		if(!TempBuffer->Buffer)
		{
			UE_LOGF(LogMetal, Fatal, "Failed to allocate MTL::Buffer in MetalTempAllocator::Allocate");
		}

		// Cursor is relative to this pooled sub-allocation; the pooled base offset is applied when addressing the parent MTL::Buffer.
		TempBuffer->Offset = 0;
	}
	
	FMetalBufferPtr Buffer = FMetalBufferPtr(new FMetalBuffer(TempBuffer->Buffer->GetMTLBuffer(),
															  NS::Range(TempBuffer->Buffer->GetOffset() + TempBuffer->Offset, AlignedSize),
															  this));
	TempBuffer->Offset += AlignedSize;
	
	if(!Buffer)
	{
		UE_LOGF(LogMetal, Fatal, "Failed to allocate FMetalBuffer in MetalTempAllocator::Allocate");
	}
	
	return Buffer;
}

void FMetalTempAllocator::Cleanup()
{
	FScopeLock lock(&AllocatorLock);
	
	TArray<FTempBufferInfo> OldBuffers;
	
	// Move all buffers that have been used in this window
	for(FTempBufferInfo TempBuffer : Buffers)
	{
		if(TempBuffer.Offset != 0)
		{
			TempBuffer.Offset = 0;
			OldBuffers.Add(TempBuffer);
		}
	}
	
	Buffers.RemoveAll([](const FTempBufferInfo& TempBuffer) { return TempBuffer.Offset != 0; });
	
	// Ensure that buffers are re-added to the pool when fences are complete (if we are below the target limit)
	FMetalDynamicRHI::Get().DeferredDelete([this, OldBuffers]()
	{
		FScopeLock lock(&AllocatorLock);
		for(const FTempBufferInfo& Buffer : OldBuffers)
		{
			if(TotalAllocated <= TargetAllocationLimit)
			{
				Buffers.Add(Buffer);
			}
			else
			{
				TotalAllocated -= Buffer.Size;
				DEC_MEMORY_STAT_BY_FName(TotalAllocationStat.GetName(), Buffer.Size);
			}
		}
	});
}
