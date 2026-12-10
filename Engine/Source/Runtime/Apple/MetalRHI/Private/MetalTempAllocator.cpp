// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

FMetalTransientAllocation FMetalTempAllocator::AllocateTransient(const uint32_t Size)
{
	const uint32 AlignedSize = Align(Size, Alignment);

	UE::TUniqueLock Lock(AllocatorLock);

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
		TempBuffer->BaseOffset = TempBuffer->Buffer->GetOffset();
		TempBuffer->BaseGPUAddress = TempBuffer->Buffer->GetGPUAddress();
		TempBuffer->BaseContents = static_cast<uint8_t*>(TempBuffer->Buffer->Contents());
	}

	FMetalTransientAllocation Allocation;
	Allocation.Buffer     = TempBuffer->Buffer->GetMTLBuffer();
	Allocation.Contents   = TempBuffer->BaseContents + TempBuffer->Offset;
	Allocation.GPUAddress = TempBuffer->BaseGPUAddress + TempBuffer->Offset;
	Allocation.Offset     = TempBuffer->BaseOffset + TempBuffer->Offset;
	Allocation.Length     = AlignedSize;

	TempBuffer->Offset += AlignedSize;

	return Allocation;
}

FMetalBufferPtr FMetalTempAllocator::Allocate(const uint32_t Size)
{
	const FMetalTransientAllocation Allocation = AllocateTransient(Size);

	FMetalBufferPtr Buffer = MakeRefCount<FMetalBuffer>(Allocation.Buffer,
														NS::Range(Allocation.Offset, Allocation.Length),
														this,
														Allocation.GPUAddress);
	if(!Buffer)
	{
		UE_LOGF(LogMetal, Fatal, "Failed to allocate FMetalBuffer in MetalTempAllocator::Allocate");
	}

	return Buffer;
}

void FMetalTempAllocator::Cleanup()
{
	UE::TUniqueLock Lock(AllocatorLock);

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
		UE::TUniqueLock Lock(AllocatorLock);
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
