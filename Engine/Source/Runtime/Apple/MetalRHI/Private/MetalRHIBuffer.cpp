// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MetalRHIBuffer.cpp: Metal RHI buffer implementation.
=============================================================================*/

#include "MetalRHIPrivate.h"
#include "Apple/ScopeAutoreleasePool.h"
#include "MetalProfiler.h"
#include "MetalCommandBuffer.h"
#include "MetalCommandQueue.h"
#include "MetalDynamicRHI.h"
#include "MetalPoolAllocator.h"
#include "Containers/ResourceArray.h"
#include "RenderUtils.h"
#include "MetalLLM.h"
#include "RHICoreBufferInitializer.h"
#include "HAL/LowLevelMemStats.h"
#include "ProfilingDebugging/AssetMetadataTrace.h"
#include <objc/runtime.h>

#define METAL_POOL_BUFFER_BACKING 1

#if STATS
#define METAL_INC_DWORD_STAT_BY(Name, Size, Usage) do { if (EnumHasAnyFlags(Usage, BUF_IndexBuffer)) { INC_DWORD_STAT_BY(STAT_MetalIndex##Name, Size); } else { INC_DWORD_STAT_BY(STAT_MetalVertex##Name, Size); } } while (false)
#else
#define METAL_INC_DWORD_STAT_BY(Name, Size, Usage)
#endif

FMetalBufferData::~FMetalBufferData()
{
    if (Data)
    {
        FMemory::Free(Data);
        Data = nullptr;
        Len = 0;
    }
}

void FMetalBufferData::InitWithSize(uint32 Size)
{
    Data = (uint8*)FMemory::Malloc(Size);
    Len = Size;
    check(Data);
}

enum class EMetalBufferUsage
{
	None = 0,
	GPUOnly = 1 << 0,
	LinearTex = 1 << 1,
};
ENUM_CLASS_FLAGS(EMetalBufferUsage);

static EMetalBufferUsage GetMetalBufferUsage(EBufferUsageFlags InUsage)
{
	EMetalBufferUsage Usage = EMetalBufferUsage::None;

	if (EnumHasAnyFlags(InUsage, BUF_VertexBuffer))
	{
		Usage |= EMetalBufferUsage::LinearTex;
	}

	if (EnumHasAnyFlags(InUsage, BUF_IndexBuffer))
	{
		Usage |= (EMetalBufferUsage::GPUOnly | EMetalBufferUsage::LinearTex);
	}

	if (EnumHasAnyFlags(InUsage, BUF_StructuredBuffer))
	{
		Usage |= EMetalBufferUsage::GPUOnly;
	}

	return Usage;
}

// Lock/unlock blit copies are in 4-byte multiples on macOS (1 byte on iOS), so the allocation has to
// be rounded up to match.
static uint32 GetBlitCompatibleSize(uint32 InSize)
{
#if PLATFORM_MAC
	return Align(InSize, 4);
#else
	return InSize;
#endif
}

bool FMetalRHIBuffer::UsePrivateMemory() const
{
	if (PlacementHeap)
	{
		return PlacementHeap->storageMode() == MTL::StorageModePrivate;
	}
	if (EnumHasAnyFlags(GetUsage(), BUF_KeepCPUAccessible) && FMetalCommandQueueBase::IsUMASystem())
	{
		return false;
	}
	return Device.SupportsFeature(EMetalFeaturesEfficientBufferBlits);
}

FMetalRHIBuffer::FMetalRHIBuffer(FRHICommandListBase& RHICmdList, FMetalDevice& MetalDevice, const FRHIBufferCreateDesc& CreateDesc, MTL::Heap* InPlacementHeap, uint64 InPlacementOffset)
	: FMetalRHIBuffer(RHICmdList, MetalDevice, CreateDesc, nullptr, InPlacementHeap, InPlacementOffset)
{
}

FMetalRHIBuffer::FMetalRHIBuffer(FRHICommandListBase& RHICmdList, FMetalDevice& MetalDevice, const FRHIBufferCreateDesc& CreateDesc, FResourceArrayUploadInterface* InResourceArray)
	: FMetalRHIBuffer(RHICmdList, MetalDevice, CreateDesc, InResourceArray, nullptr, 0)
{
}

FMetalRHIBuffer::FMetalRHIBuffer(FRHICommandListBase& RHICmdList, FMetalDevice& MetalDevice, const FRHIBufferCreateDesc& CreateDesc,
								 FResourceArrayUploadInterface* InResourceArray, MTL::Heap* InPlacementHeap, uint64 InPlacementOffset)
	: FRHIBuffer(CreateDesc)
	, Device(MetalDevice)
	, Size(CreateDesc.Size)
	, Mode(BUFFER_STORAGE_MODE)
	, PlacementHeap(InPlacementHeap)
	, PlacementOffset(InPlacementOffset)
	, bMemoryUntouched(!EnumHasAnyFlags(CreateDesc.Usage, BUF_UnorderedAccess) || CreateDesc.InitAction != ERHIBufferInitAction::Default)
{
#if METAL_RHI_RAYTRACING
	if (EnumHasAnyFlags(CreateDesc.Usage, BUF_AccelerationStructure))
	{
		AccelerationStructure = Device.GetResourceHeap().CreateAccelerationStructure(Size);
		return;
	}
#endif

	const EMetalBufferUsage MetalUsage = GetMetalBufferUsage(CreateDesc.Usage);

	// Transient buffers bypass MetalModifyBufferCreateDesc, so they carry no lifetime flag.
	if (!InPlacementHeap)
	{
		const uint32 LifetimeFlagCount =
			  (uint32)EnumHasAnyFlags(CreateDesc.Usage, BUF_Static)
			+ (uint32)EnumHasAnyFlags(CreateDesc.Usage, BUF_Dynamic)
			+ (uint32)EnumHasAnyFlags(CreateDesc.Usage, BUF_Volatile)
			+ (uint32)EnumHasAnyFlags(CreateDesc.Usage, BUF_NullResource);

		check(LifetimeFlagCount == 1);
	}

	Mode = UsePrivateMemory() ? MTL::StorageModePrivate : BUFFER_STORAGE_MODE;
	
	if (CreateDesc.Size)
	{
		checkf(CreateDesc.Size <= Device.GetDevice()->maxBufferLength(), TEXT("Requested buffer size larger than supported by device."));

		Size = GetBlitCompatibleSize(CreateDesc.Size);

		AllocateBuffer();
	}

	if (InResourceArray && CreateDesc.Size > 0)
	{
		check(CreateDesc.Size == InResourceArray->GetResourceDataSize());

		if (Mode == MTL::StorageModePrivate)
		{
			if (RHICmdList.IsBottomOfPipe())
			{
				void* Backing = this->Lock(RHICmdList, RLM_WriteOnly, 0, CreateDesc.Size);
				FMemory::Memcpy(Backing, InResourceArray->GetResourceData(), CreateDesc.Size);
				this->Unlock(RHICmdList);
			}
			else
			{
				void* Result = FMemory::Malloc(CreateDesc.Size, 16);
				FMemory::Memcpy(Result, InResourceArray->GetResourceData(), CreateDesc.Size);

				RHICmdList.EnqueueLambda(
					[this, Result, InSize = CreateDesc.Size](FRHICommandListBase& RHICmdList)
					{
						void* Backing = this->Lock(RHICmdList, RLM_WriteOnly, 0, InSize);
						FMemory::Memcpy(Backing, Result, InSize);
						this->Unlock(RHICmdList);
						FMemory::Free(Result);
					});
			}
		}
		else
		{
			FMetalBufferPtr TheBuffer = GetCurrentBuffer();
			FMemory::Memcpy(TheBuffer->Contents(), InResourceArray->GetResourceData(), CreateDesc.Size);
			bMemoryUntouched = false;
		}

		// Discard the resource array's contents.
		InResourceArray->Discard();
	}
}

FMetalRHIBuffer::~FMetalRHIBuffer()
{
    ReleaseOwnership();
}

void FMetalRHIBuffer::SetupWriteLockBuffer(FRHICommandListBase& RHICmdList, FMetalBufferPtr&& InBuffer, uint32 WriteOffset, uint32 WriteSize)
{
	checkf(!PlacementHeap, TEXT("Cannot orphan-on-write a transient, heap-placed buffer."));

	FMetalBufferPtr OldBuffer = CurrentBuffer;
	SetupBackingBuffer(MoveTemp(InBuffer));
	bMemoryUntouched = false;

	FMetalRHICommandContext& Context = FMetalRHICommandContext::Get(RHICmdList);

	// A partial lock at a nonzero offset keeps the bytes it doesn't write; a partial lock at offset 0 discards them.
	// Volatile buffers can be locked inside a render pass, where no blit can be encoded, so like a D3D12 rename they discard them too.
	// The copies are recorded on the graphics context, so they read the old backing after the GPU work recorded before this lock.
	const bool bPreservesUnlockedBytes = OldBuffer && WriteOffset > 0 && !EnumHasAnyFlags(GetUsage(), BUF_Volatile);
	if (bPreservesUnlockedBytes)
	{
		const MTL::Stages GPUAccessStages = MTL::StageDispatch | MTL::StageBlit | MTL::StageAccelerationStructure;
		const bool bResourceAlias = false;
		Context.SetIntraPassBarrier(GPUAccessStages, MTL::StageBlit, bResourceAlias);

		const uint32 WriteEnd = WriteOffset + WriteSize;
		Context.CopyFromBufferToBuffer(OldBuffer, 0, CurrentBuffer, 0, WriteOffset);
		if (WriteEnd < Size)
		{
			Context.CopyFromBufferToBuffer(OldBuffer, WriteEnd, CurrentBuffer, WriteEnd, Size - WriteEnd);
		}

		// Lock copies aren't modeled by RHI transitions, so order later readers in this encoder after them.
		Context.SetIntraPassBarrier(MTL::StageBlit, GPUAccessStages, bResourceAlias);
	}

	UpdateLinkedViews(&Context);
}

void FMetalRHIBuffer::GetAllocationSizeAndAlignment(EBufferUsageFlags InUsage, uint32 InSize, uint32& OutAllocSize, uint32& OutAlignment)
{
	// Rounded here, not by the callers, so a heap reservation can't come out smaller than what
	// AllocateBuffer goes on to request. Idempotent for an already-rounded size.
	const uint32 BaseSize = GetBlitCompatibleSize(InSize);

	uint32 AllocSize = BaseSize;

	const bool bWantsView = EnumHasAnyFlags(InUsage, BUF_ShaderResource | BUF_UnorderedAccess);

	// These allocations will not go into the pool.
	uint32 RequestedBufferOffsetAlignment = BufferOffsetAlignment;
	if(bWantsView)
	{
		// Buffer backed linear textures have specific align requirements
		// We don't know upfront the pixel format that may be requested for an SRV so we can't use minimumLinearTextureAlignmentForPixelFormat:
		RequestedBufferOffsetAlignment = BufferBackedLinearTextureOffsetAlignment;
	}

	const EMetalBufferUsage MetalUsage = GetMetalBufferUsage(InUsage);

	if (EnumHasAnyFlags(MetalUsage, EMetalBufferUsage::LinearTex))
	{
		if (EnumHasAnyFlags(InUsage, BUF_UnorderedAccess))
		{
			// Padding for write flushing when not using linear texture bindings for buffers
			AllocSize = Align(AllocSize + 512, 1024);
		}

		if (bWantsView)
		{
			uint32 NumElements = AllocSize;
			uint32 SizeX = NumElements;
			uint32 SizeY = 1;
			uint32 Dimension = GMaxTextureDimensions;
			while (SizeX > GMaxTextureDimensions)
			{
				while((NumElements % Dimension) != 0)
				{
					check(Dimension >= 1);
					Dimension = (Dimension >> 1);
				}
				SizeX = Dimension;
				SizeY = NumElements / Dimension;
				if(SizeY > GMaxTextureDimensions)
				{
					Dimension <<= 1;
					checkf(SizeX <= GMaxTextureDimensions, TEXT("Calculated width %u is greater than maximum permitted %d when converting buffer of size %u to a 2D texture."), Dimension, (int32)GMaxTextureDimensions, AllocSize);
					if(Dimension <= GMaxTextureDimensions)
					{
						AllocSize = Align(BaseSize, Dimension);
						NumElements = AllocSize;
						SizeX = NumElements;
					}
					else
					{
						// We don't know the Pixel Format and so the bytes per element for the potential linear texture
						// Use max texture dimension as the align to be a worst case rather than crashing
						AllocSize = Align(BaseSize, GMaxTextureDimensions);
						break;
					}
				}
			}

			AllocSize = Align(AllocSize, 1024);
		}
	}

	OutAllocSize = Align(AllocSize, RequestedBufferOffsetAlignment);
	OutAlignment = RequestedBufferOffsetAlignment;
}

FMetalBufferPtr FMetalRHIBuffer::CreateBackingBuffer()
{
	MTL_SCOPED_AUTORELEASE_POOL;

	uint32 AllocSize = 0;
	uint32 RequestedBufferOffsetAlignment = 0;
	GetAllocationSizeAndAlignment(GetDesc().Usage, Size, AllocSize, RequestedBufferOffsetAlignment);

	FMetalBufferPtr Buffer = nullptr;

	const bool bUsePlacement = (PlacementHeap != nullptr);
	if (bUsePlacement)
	{
		const NS::UInteger PlacedOptions = (((NS::UInteger)Mode) << MTL::ResourceStorageModeShift);

		MTL::Buffer* PlacedBuffer = PlacementHeap->newBuffer(AllocSize, (MTL::ResourceOptions)PlacedOptions, PlacementOffset);
		METAL_FATAL_ASSERT(PlacedBuffer, "Failed to place a %u byte buffer at heap offset %llu", AllocSize, PlacementOffset);

		// FreePolicy::Owner releases the MTLBuffer object; the memory belongs to the heap.
		Buffer = FMetalBufferPtr(new FMetalBuffer(PlacedBuffer, FMetalBuffer::FreePolicy::Owner));
	}
	else
#if METAL_POOL_BUFFER_BACKING
	{
		FMetalPooledBufferArgs ArgsCPU(&Device, AllocSize, GetDesc().Usage, Mode);

		// Claim the allocation so defrag can relocate it through OnAllocationMoved.
		ArgsCPU.Owner = this;

		Buffer = Device.CreatePooledBuffer(ArgsCPU);
	}
#else
	{
		NS::UInteger Options = (((NS::UInteger) Mode) << MTL::ResourceStorageModeShift);

		// Allocate one.
		MTL::Buffer* BufferPtr = Device.GetDevice()->newBuffer(AllocSize, (MTL::ResourceOptions) Options);
		Buffer = FMetalBufferPtr(new FMetalBuffer(BufferPtr, FMetalBuffer::FreePolicy::Owner));

		METAL_FATAL_ASSERT(Buffer, "Failed to create buffer of size %u and resource options %u", Size, (uint32)Options);

#if RHI_USE_RESOURCE_DEBUG_NAME
		const bool bIsStatic = EnumHasAnyFlags(GetDesc().Usage, BUF_Static);
		if(bIsStatic)
		{
			FString Label = FString::Printf(TEXT("Static on frame %u"), Device.GetFrameNumberRHIThread());
			BufferPtr->setLabel(FStringToNSString(Label));
		}
		else
		{
			FString Label = FString::Printf(TEXT("Buffer on frame %u"), Device.GetFrameNumberRHIThread());
			BufferPtr->setLabel(FStringToNSString(Label));
		}
#endif
	}
#endif

	check(Buffer);
	check(AllocSize <= Buffer->GetLength());
	check(Buffer->GetMTLBuffer()->storageMode() == Mode);

#if RHI_USE_RESOURCE_DEBUG_NAME
	// Pooled sub-allocations share a parent MTLBuffer, so only label when we own the whole thing.
	if (Buffer->GetOffset() == 0 && Buffer->GetLength() == Buffer->GetMTLBuffer()->length())
	{
		Buffer->SetLabel(TCHAR_TO_UTF8(*GetName().ToString()));
	}
#endif

	return Buffer;
}

void FMetalRHIBuffer::SetupBackingBuffer(FMetalBufferPtr&& InBuffer)
{
	check(InBuffer);

	if (CurrentBuffer)
	{
		check(!PlacementHeap);
		ReleaseBuffer();
	}

	// Transient memory is accounted for by the heap, not per-resource (as in D3D12).
	if (!PlacementHeap)
	{
		MetalBufferStats::UpdateBufferStats(GetDesc(), InBuffer->GetLength(), true);
	}

	CurrentBuffer = MoveTemp(InBuffer);
}

void FMetalRHIBuffer::AllocateBuffer()
{
	SetupBackingBuffer(CreateBackingBuffer());
}

void FMetalRHIBuffer::ReleaseBuffer()
{
	if(CurrentBuffer)
	{
		if (!PlacementHeap)
		{
			MetalBufferStats::UpdateBufferStats(GetDesc(), CurrentBuffer->GetLength(), false);
		}

		METAL_INC_DWORD_STAT_BY(MemFreed, CurrentBuffer->GetLength(), GetUsage());

		// Disown the pooled block before handing the buffer to deferred deletion.
		if (IMetalBufferAllocator* BufferAllocator = CurrentBuffer->GetAllocator())
		{
			if (FMetalPoolAllocator* PoolAllocator = BufferAllocator->AsPoolAllocator())
			{
				PoolAllocator->ClearAllocationOwner(CurrentBuffer.GetReference());
			}
		}

		FMetalDynamicRHI::Get().DeferredDelete(CurrentBuffer);
		CurrentBuffer.SafeRelease();
	}
} 

bool FMetalRHIBuffer::OnAllocationMoved(const FRHIPoolMoveRequest& Request)
{
	const bool bInvalidBuffer = !CurrentBuffer;

	// Placement-heap buffers belong to a transient heap, not a pool.
	const bool bHasPlacementHeap = PlacementHeap != nullptr;

	if (bInvalidBuffer || bHasPlacementHeap)
	{
		return false;
	}

	IMetalBufferAllocator* BufferAllocator = CurrentBuffer->GetAllocator();
	FMetalPoolAllocator* Allocator = BufferAllocator ? BufferAllocator->AsPoolAllocator() : nullptr;
	if (Allocator == nullptr)
	{
		return false;	// legacy heap, magazine, ring or temp allocator
	}

	// Can't transfer if lock is inflight or transfer is in progress.
	if (CurrentLockMode != RLM_Num || TransferBuffer.IsValid())
	{
		return false;
	}

#if METAL_RHI_RAYTRACING
	// TODO: Carl - AS currently not supported
	if (IsAccelerationStructure())
	{
		return false;
	}
#endif

	MTL_SCOPED_AUTORELEASE_POOL;

	FRHIPoolAllocationData& NewData = *Request.NewData;
	const uint32 AllocSize = CurrentBuffer->GetLength();
	const uint32 NewOffset = NewData.GetOffset();

	FMetalBufferPtr NewBuffer;
	if (Allocator->GetConfig().Strategy == ERHIResourceAllocationStrategy::PlacedResource)
	{
		MTL::Heap* Heap = Allocator->GetHeapForBlock(NewData);
		const MTL::ResourceOptions Options = MetalResourceOptionsForClass(Allocator->GetConfig().MemoryClass, Device.IsMetal4Device());
		NewBuffer = FMetalBufferPtr(new FMetalBuffer(Heap->newBuffer(AllocSize, Options, NewOffset), NS::Range(0, AllocSize), Allocator));
	}
	else
	{
		NewBuffer = FMetalBufferPtr(new FMetalBuffer(Allocator->GetBackingBufferForBlock(NewData), NS::Range(NewOffset, AllocSize), Allocator));
	}

	if (!NewBuffer || !NewBuffer->GetMTLBuffer())
	{
		return false;
	}

	Allocator->RekeyLiveAllocation(CurrentBuffer.GetReference(), NewBuffer.GetReference());
	CurrentBuffer = NewBuffer;

	// Repoints every linked SRV/UAV and their bindless descriptors
	FMetalContextArray MetalContexts(Request.Contexts);
	UpdateLinkedViews(MetalContexts[ERHIPipeline::Graphics]);

	return true;
}

void FMetalRHIBuffer::AllocTransferBuffer(bool bOnRHIThread, uint32 InSize, EResourceLockMode LockMode)
{
	check(!TransferBuffer);
	FMetalPooledBufferArgs ArgsCPU(&Device, InSize, BUF_Dynamic, MTL::StorageModeShared);
	TransferBuffer = Device.CreatePooledBuffer(ArgsCPU);
	check(TransferBuffer);
	METAL_INC_DWORD_STAT_BY(MemAlloc, InSize, GetUsage());
	METAL_FATAL_ASSERT(TransferBuffer, "Failed to create buffer of size %u and storage mode %u", InSize, (uint32)MTL::StorageModeShared);
}

bool FMetalRHIBuffer::RequiresTransferBuffer()
{
	const bool bIsStatic = EnumHasAnyFlags(GetUsage(), BUF_Static);
	return (Mode == MTL::StorageModePrivate || (Mode == MTL::StorageModeShared && bIsStatic)) || PlacementHeap != nullptr;
}

static uint32 AdjustLockSize(uint32 InLockSize, uint32 Offset, uint32 BufferSize)
{
#if PLATFORM_MAC
	// Blit encoder validation error, lock size and subsequent blit copy unlock operations need to be in 4 byte multiples on macOS
	return FMath::Min(Align(InLockSize, 4), BufferSize - Offset);
#else
	return InLockSize;
#endif
}

static void CheckWriteLockRange(uint32 Offset, uint32 InLockSize, uint32 LogicalBufferSize)
{
#if PLATFORM_MAC
	// Blit offsets and sizes must be 4-byte multiples on macOS, so an unaligned lock inside the buffer can't be copied exactly.
	// Rounding up is only harmless for a lock that runs to the logical end: the extra bytes land in the alignment padding.
	const bool bLockEndsAtBufferEnd = Offset + InLockSize == LogicalBufferSize;
	checkf(Offset == 0 || (Offset % 4 == 0 && (InLockSize % 4 == 0 || bLockEndsAtBufferEnd)), TEXT("Write locks at a nonzero offset need a 4-byte aligned offset and size (offset %u, size %u)."), Offset, InLockSize);
#endif
}

void* FMetalRHIBuffer::Lock(FRHICommandListBase& RHICmdList, EResourceLockMode InLockMode, uint32 Offset, uint32 InSize)
{
	check(CurrentLockMode == RLM_Num);
	check(LockSize == 0 && LockOffset == 0);	
	check(!TransferBuffer);

	const bool bWriteLock = InLockMode == RLM_WriteOnly;
	if (bWriteLock)
	{
		CheckWriteLockRange(Offset, InSize, GetSize());
	}

	InSize = AdjustLockSize(InSize, Offset, Size);

	const bool bIsStatic = EnumHasAnyFlags(GetUsage(), EBufferUsageFlags::Static);

	void* ReturnPointer = nullptr;

	uint32 Len = GetCurrentBuffer()->GetLength(); // all buffers should have the same length or we are in trouble.
	check(Len >= InSize);

	if (bWriteLock)
	{
		const bool bUseTransferBuffer = RequiresTransferBuffer();

		// If the memory is still untouched then use the current buffer
		bool bValidFirstLock = bMemoryUntouched && CurrentBuffer;

		if (!bValidFirstLock && (!bIsStatic || bUseTransferBuffer))
		{
			SetupWriteLockBuffer(RHICmdList, CreateBackingBuffer(), Offset, InSize ? InSize : Size);
		}

		bMemoryUntouched = false;

		check(!PlacementHeap);

		if(bUseTransferBuffer)
		{			
			TransferBuffer = Device.GetTransferAllocator()->Allocate(Len);
			ReturnPointer = TransferBuffer->Contents();
			check(ReturnPointer != nullptr);
		}
		else
		{
			check(GetCurrentBuffer());
			ReturnPointer = GetCurrentBuffer()->Contents();
			check(ReturnPointer != nullptr);
		}
	}
	else
	{
		check(InLockMode == EResourceLockMode::RLM_ReadOnly);
		// assumes offset is 0 for reads.
		check(Offset == 0);

		check(!PlacementHeap);

		if (Mode == MTL::StorageModePrivate)
		{
			check(!TransferBuffer);
			SCOPE_CYCLE_COUNTER(STAT_MetalBufferPageOffTime);
			AllocTransferBuffer(true, Len, RLM_WriteOnly);
			check(TransferBuffer->GetLength() >= InSize);
			
			FRHICommandListImmediate& ImmediateCmdList = RHICmdList.GetAsImmediate();
			
			ImmediateCmdList.EnqueueLambda([this, InTransferBuffer=TransferBuffer](FRHICommandListBase& ExecutingCmdList)
			{
				FMetalRHICommandContext& Context = FMetalRHICommandContext::Get(ExecutingCmdList);
				Context.CopyFromBufferToBuffer(GetCurrentBuffer(), 0, InTransferBuffer, 0, GetCurrentBuffer()->GetLength());
			});
			
			//kick the current command buffer.
			ImmediateCmdList.SubmitAndBlockUntilGPUIdle();
			
			ReturnPointer = TransferBuffer->Contents();
		}
		else
		{
			// Shared
            ReturnPointer = GetCurrentBuffer()->Contents();
		}

		check(ReturnPointer);
	} // Read Path

	check(GetCurrentBuffer());
	check((!GetCurrentBuffer()->GetMTLBuffer()->heap() && !GetCurrentBuffer()->GetMTLBuffer()->isAliasable()) || GetCurrentBuffer()->GetMTLBuffer()->heap() != nullptr);
	
	LockOffset = Offset;
	LockSize = InSize;
	CurrentLockMode = InLockMode;
	
	if(InSize == 0)
	{
		LockSize = Len;
	}
	
	ReturnPointer = ((uint8*) (ReturnPointer)) + Offset;
	return ReturnPointer;
}

void FMetalRHIBuffer::Unlock(FRHICommandListBase& RHICmdList)
{
	FMetalBufferPtr CurrentBufferToUnlock = GetCurrentBuffer();
	
	check(CurrentBufferToUnlock);
	check(LockSize > 0);
	const bool bWriteLock = CurrentLockMode == RLM_WriteOnly;
	const bool bIsStatic = EnumHasAnyFlags(GetUsage(), BUF_Static);
	
	if (bWriteLock)
	{
		check(LockOffset + LockSize <= CurrentBufferToUnlock->GetLength());

		// Use transfer buffer for writing into 'Static' buffers as they could be in use by GPU atm
		// Initialization of 'Static' buffers still uses direct copy when possible
		const bool bUseTransferBuffer = RequiresTransferBuffer();
		
		if (bUseTransferBuffer)
		{
			FMetalRHIUploadContext& UploadContext = static_cast<FMetalRHIUploadContext&>(RHICmdList.GetUploadContext());
			
			UploadContext.EnqueueFunction([&InDevice=Device, Offset=LockOffset, Size=LockSize, Dest=CurrentBufferToUnlock, InTransferBuffer=TransferBuffer](FMetalRHICommandContext* Context)
			{
				Context->CopyFromBufferToBuffer(InTransferBuffer, Offset, Dest, Offset, Size);
				FMetalDynamicRHI::Get().DeferredDelete(InTransferBuffer);
			});
			
			TransferBuffer = nullptr;
		}
		else
		{
			// shared buffers are always mapped so nothing happens
			check(Mode == MTL::StorageModeShared);
		}
	}
	else
	{
		check(CurrentLockMode == RLM_ReadOnly);
		if(TransferBuffer)
		{
			check(Mode == MTL::StorageModePrivate);
			FMetalDynamicRHI::Get().DeferredDelete(TransferBuffer);
			TransferBuffer = nullptr;
		}
	}

	check(!TransferBuffer);
	CurrentLockMode = RLM_Num;
	LockSize = 0;
	LockOffset = 0;
}

void FMetalRHIBuffer::UploadTransferBuffer(FRHICommandListBase& RHICmdList, FMetalBufferPtr&& InTransferBuffer, uint32 UploadOffset, uint32 UploadSize)
{
	check(InTransferBuffer);
	check(UploadSize);
	check(!PlacementHeap);

	RHICmdList.EnqueueLambda(
		[this, InTransferBuffer = MoveTemp(InTransferBuffer), UploadOffset, UploadSize](FRHICommandListBase& RHICmdList) mutable
		{
			if (!(bMemoryUntouched && CurrentBuffer))
			{
				SetupWriteLockBuffer(RHICmdList, CreateBackingBuffer(), UploadOffset, UploadSize);
			}
			
			bMemoryUntouched = false;
				
			FMetalRHIUploadContext& UploadContext = static_cast<FMetalRHIUploadContext&>(RHICmdList.GetUploadContext());

			UploadContext.EnqueueFunction(
				[InTransferBuffer = MoveTemp(InTransferBuffer), CurrentBuffer=CurrentBuffer, UploadOffset, UploadSize](FMetalRHICommandContext* Context)
				{
					Context->CopyFromBufferToBuffer(InTransferBuffer, 0, CurrentBuffer, UploadOffset, UploadSize);
					FMetalDynamicRHI::Get().DeferredDelete(InTransferBuffer);
				});
		});

	RHICmdList.RHIThreadFence(true);
}

void FMetalRHIBuffer::TakeOwnership(FMetalRHIBuffer& Other)
{
    check(Other.CurrentLockMode == RLM_Num);

    // Clean up any resource this buffer already owns
    ReleaseOwnership();

    // Transfer ownership of Other's resources to this instance
    FRHIBuffer::TakeOwnership(Other);

	CurrentBuffer = Other.CurrentBuffer;
    TransferBuffer = Other.TransferBuffer;
    CurrentLockMode = Other.CurrentLockMode;
    LockOffset = Other.LockOffset;
    LockSize = Other.LockSize;
    Size = Other.Size;
    Mode = Other.Mode;
    
	// If pool allocated we need to change owner
	if (CurrentBuffer && CurrentBuffer->GetAllocator())
	{
		if (FMetalPoolAllocator* Allocator = CurrentBuffer->GetAllocator()->AsPoolAllocator())
		{
			Allocator->TransferAllocationOwner(CurrentBuffer.GetReference(), this);
		}
	}

	Other.CurrentBuffer.SafeRelease();
    Other.TransferBuffer = nullptr;
    Other.CurrentLockMode = RLM_Num;
    Other.LockOffset = 0;
    Other.LockSize = 0;
    Other.Size = 0;
}

void FMetalRHIBuffer::ReleaseOwnership()
{
    if(TransferBuffer)
    {
        METAL_INC_DWORD_STAT_BY(MemFreed, TransferBuffer->GetLength(), GetUsage());
		FMetalDynamicRHI::Get().DeferredDelete(TransferBuffer);
    }
    
	ReleaseBuffer();

#if METAL_RHI_RAYTRACING
    if (EnumHasAnyFlags(GetUsage(), BUF_AccelerationStructure))
    {
		FMetalDynamicRHI::Get().DeferredDelete(AccelerationStructure);
        AccelerationStructure = nullptr;
    }
#endif // METAL_RHI_RAYTRACING
	
	FRHIBuffer::ReleaseOwnership();
}

static FRHIBufferCreateDesc MetalModifyBufferCreateDesc(const FRHIBufferCreateDesc& InCreateDesc)
{
	FRHIBufferCreateDesc CreateDesc(InCreateDesc);

	// No life-time usage information? Enforce Dynamic.
	if (!EnumHasAnyFlags(CreateDesc.Usage, EBufferUsageFlags::Static | EBufferUsageFlags::Dynamic | EBufferUsageFlags::Volatile | EBufferUsageFlags::NullResource))
	{
		CreateDesc.AddUsage(EBufferUsageFlags::Dynamic);
	}

	return CreateDesc;
}

FRHIBufferInitializer FMetalDynamicRHI::RHICreateBufferInitializer(FRHICommandListBase& RHICmdList, const FRHIBufferCreateDesc& InCreateDesc)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	const FRHIBufferCreateDesc CreateDesc = MetalModifyBufferCreateDesc(InCreateDesc);
	LLM_SCOPE_DYNAMIC_STAT_OBJECTPATH_FNAME(CreateDesc.OwnerName, ELLMTagSet::Assets);
	LLM_SCOPE_DYNAMIC_STAT_OBJECTPATH_FNAME(CreateDesc.GetTraceClassName(), ELLMTagSet::AssetClasses);
	UE_TRACE_METADATA_SCOPE_ASSET_FNAME(CreateDesc.DebugName, CreateDesc.GetTraceClassName(), CreateDesc.OwnerName);

	// TODO: Can Metal use UE::RHICore::CreateUnifiedMemoryBufferInitializer ?

	FMetalRHIBuffer* Buffer = new FMetalRHIBuffer(RHICmdList, *Device, CreateDesc, CreateDesc.InitialData);

	if (CreateDesc.IsNull() || CreateDesc.InitAction == ERHIBufferInitAction::ResourceArray || CreateDesc.InitAction == ERHIBufferInitAction::Default)
	{
		return UE::RHICore::FDefaultBufferInitializer(RHICmdList, Buffer);
	}

	if (CreateDesc.InitAction == ERHIBufferInitAction::Zeroed)
	{
		void* WritableData = RHICmdList.LockBuffer(Buffer, 0, CreateDesc.Size, RLM_WriteOnly);
		FMemory::Memzero(WritableData, CreateDesc.Size);
		RHICmdList.UnlockBuffer(Buffer);

		return UE::RHICore::FDefaultBufferInitializer(RHICmdList, Buffer);
	}

	if (CreateDesc.InitAction == ERHIBufferInitAction::Initializer)
	{
		// Use LockBuffer + UnlockBuffer to allow the caller to write initial buffer data
		return UE::RHICore::FLockBufferInitializer(RHICmdList, Buffer);
	}

	return UE::RHICore::HandleUnknownBufferInitializerInitAction(RHICmdList, CreateDesc);
}

struct FMetalRHILockBuffer
{
	FMetalRHILockBuffer(FMetalBufferPtr&& InBuffer)
		: Buffer(MoveTemp(InBuffer))
	{
	}
	
	FMetalBufferPtr Buffer;
};

static FLockTracker GBufferLockTracker;

void* FMetalDynamicRHI::RHILockBuffer(class FRHICommandListBase& RHICmdList, FRHIBuffer* BufferRHI, uint32 Offset, uint32 SizeRHI, EResourceLockMode LockMode)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	FMetalRHIBuffer* Buffer = ResourceCast(BufferRHI);

	if (RHICmdList.IsTopOfPipe())
	{
		void* Result = nullptr;
		if (LockMode != RLM_WriteOnly)
		{
			Result = Buffer->Lock(RHICmdList, LockMode, Offset, SizeRHI);

			GBufferLockTracker.Lock(Buffer, nullptr, Offset, SizeRHI, LockMode);
		}
		else
		{
			QUICK_SCOPE_CYCLE_COUNTER(STAT_RHIMETHOD_LockBuffer_Malloc);
			CheckWriteLockRange(Offset, SizeRHI, Buffer->GetSize());
			
			if (Buffer->RequiresTransferBuffer())
			{
				// Unlock copies AdjustLockSize bytes (a 4-byte multiple on macOS), so the staging memory has to cover that much.
				const uint32 TempSize = AdjustLockSize(SizeRHI, Offset, Buffer->Size);
				FMetalBufferPtr TempBuffer = Device->GetResourceHeap().CreateBuffer(TempSize, BufferBackedLinearTextureOffsetAlignment, BUF_Dynamic, MTL::ResourceCPUCacheModeDefaultCache | MTL::ResourceStorageModeShared, true);

				Result = TempBuffer->Contents();

				GBufferLockTracker.Lock(Buffer, new FMetalRHILockBuffer(MoveTemp(TempBuffer)), Offset, SizeRHI, LockMode);
			}
			else
			{
				// Storage is already Shared here, so rename up front and hand back the replacement's
				// own memory: the caller writes straight into what the GPU will read, with no shadow
				// copy at unlock. The outgoing backing stays live for in-flight work until
				// ReleaseBuffer's deferred delete retires it.
				FMetalBufferPtr PendingBuffer = Buffer->CreateBackingBuffer();
				Result = (uint8*)PendingBuffer->Contents() + Offset;

				GBufferLockTracker.Lock(Buffer, new FMetalRHILockBuffer(MoveTemp(PendingBuffer)), Offset, SizeRHI, LockMode);
			}
		}

		return Result;
	}
	
	return Buffer->Lock(RHICmdList, LockMode, Offset, SizeRHI);
}

void FMetalDynamicRHI::RHIUnlockBuffer(class FRHICommandListBase& RHICmdList, FRHIBuffer* BufferRHI)
{
	MTL_SCOPED_AUTORELEASE_POOL;
	QUICK_SCOPE_CYCLE_COUNTER(STAT_FDynamicRHI_UnlockBuffer_RenderThread);

	FMetalRHIBuffer* Buffer = ResourceCast(BufferRHI);

	if (RHICmdList.IsTopOfPipe())
	{
		FLockTracker::FLockParams Params = GBufferLockTracker.Unlock(Buffer);

		if (Params.LockMode != RLM_WriteOnly)
		{
			Buffer->Unlock(RHICmdList);
		}
		else
		{
			const uint32 WriteSize = AdjustLockSize(Params.BufferSize, Params.Offset, Buffer->Size);

			if (Buffer->RequiresTransferBuffer())
			{
				FMetalRHILockBuffer* LockBuffer = reinterpret_cast<FMetalRHILockBuffer*>(Params.Buffer);

				Buffer->UploadTransferBuffer(RHICmdList, MoveTemp(LockBuffer->Buffer), Params.Offset, WriteSize);

				delete LockBuffer;
			}
			else
			{
				check(Params.Buffer);

				FMetalRHILockBuffer* LockBuffer = reinterpret_cast<FMetalRHILockBuffer*>(Params.Buffer);
				FMetalBufferPtr PendingBuffer = MoveTemp(LockBuffer->Buffer);
				delete LockBuffer;

				RHICmdList.EnqueueLambda([Buffer, PendingBuffer = MoveTemp(PendingBuffer), WriteOffset = Params.Offset, WriteSize](FRHICommandListBase& RHICmdList) mutable
				{
					QUICK_SCOPE_CYCLE_COUNTER(STAT_FRHICommandUpdateBuffer_Execute);

					Buffer->SetupWriteLockBuffer(RHICmdList, MoveTemp(PendingBuffer), WriteOffset, WriteSize);
				});
				RHICmdList.RHIThreadFence(true);
			}
		}
	}
	else
	{
		Buffer->Unlock(RHICmdList);
	}
}

void* FMetalDynamicRHI::LockBuffer_BottomOfPipe(FRHICommandListBase& RHICmdList, FRHIBuffer* BufferRHI, uint32 Offset, uint32 Size, EResourceLockMode LockMode)
{
    MTL_SCOPED_AUTORELEASE_POOL;
    
	FMetalRHIBuffer* Buffer = ResourceCast(BufferRHI);

	// default to buffer memory
	return Buffer->Lock(RHICmdList, LockMode, Offset, Size);
}

void FMetalDynamicRHI::UnlockBuffer_BottomOfPipe(FRHICommandListBase& RHICmdList, FRHIBuffer* BufferRHI)
{
    MTL_SCOPED_AUTORELEASE_POOL;
    
    FMetalRHIBuffer* Buffer = ResourceCast(BufferRHI);
	Buffer->Unlock(RHICmdList);
}

#if ENABLE_LOW_LEVEL_MEM_TRACKER || UE_MEMORY_TRACE_ENABLED
void FMetalRHIBuffer::UpdateAllocationTags()
{
	if(CurrentBuffer)
	{	
		MetalLLM::LogFreeBufferNative(CurrentBuffer->GetMTLBuffer());
		MetalLLM::LogAllocBufferNative(CurrentBuffer->GetMTLBuffer());
	}
} 

void FMetalDynamicRHI::RHIUpdateAllocationTags(FRHICommandListBase& RHICmdList, FRHIBuffer* Buffer)
{
	check(RHICmdList.IsBottomOfPipe());
	ResourceCast(Buffer)->UpdateAllocationTags();
}
#endif

