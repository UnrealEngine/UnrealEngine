// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "Misc/ScopeLock.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RHICoreStats.h"
#include "RenderUtils.h"
#include "MetalLLM.h"
#include "RHICoreBufferInitializer.h"
#include "HAL/LowLevelMemStats.h"
#include "ProfilingDebugging/AssetMetadataTrace.h"
#include <objc/runtime.h>

#define METAL_POOL_BUFFER_BACKING 1

static_assert(GRHIGlobals.ReservedResources.TileSizeInBytes == 65536, "Metal reserved resources map 64 KB pages (MTL::SparsePageSize64)");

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

	const bool bReservedResource = EnumHasAnyFlags(CreateDesc.Usage, EBufferUsageFlags::ReservedResource);
	ensureMsgf(!bReservedResource || Device.SupportsReservedResources(),
		TEXT("Reserved buffer '%s' requested on a device without reserved resource support; creating it fully backed."), CreateDesc.DebugName ? CreateDesc.DebugName : TEXT(""));

	if (bReservedResource && Device.SupportsReservedResources())
	{
		const TCHAR* DebugName = CreateDesc.DebugName ? CreateDesc.DebugName : TEXT("");

		// A reserved buffer has no physical memory until a commit, so nothing can be written at creation.
		checkf(!InResourceArray && CreateDesc.InitAction == ERHIBufferInitAction::Default,
			TEXT("Reserved buffer '%s' can't take initial data."), DebugName);
		checkf(!EnumHasAnyFlags(CreateDesc.Usage, BUF_Dynamic | BUF_Volatile | BUF_KeepCPUAccessible),
			TEXT("Reserved buffer '%s' can't be Dynamic, Volatile or KeepCPUAccessible: its sparse MTLBuffer is private and is never renamed."), DebugName);
		checkf(!InPlacementHeap, TEXT("Reserved buffer '%s' can't be placed in a transient heap."), DebugName);
		checkf(CreateDesc.Stride <= uint32(GRHIGlobals.ReservedResources.TileSizeInBytes),
			TEXT("Reserved buffer '%s' has a stride of %u bytes, larger than a %d byte tile."), DebugName, CreateDesc.Stride, GRHIGlobals.ReservedResources.TileSizeInBytes);
		checkf(CreateDesc.Size > 0, TEXT("Reserved buffer '%s' has no size."), DebugName);

		Mode = MTL::StorageModePrivate;
		Size = GetBlitCompatibleSize(CreateDesc.Size);

		CreateReservedBuffer();
		return;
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
	if (ReservedData)
	{
		// Pending commits hold a reference to the buffer, so the submission thread is done with ReservedData.
		ReleaseBuffer();
		Device.ReleaseReservedBuffer(MoveTemp(ReservedData));
		check(!ReservedData);
	}

    ReleaseOwnership();
}

void FMetalRHIBuffer::CreateReservedBuffer()
{
	check(!CurrentBuffer && !ReservedData);

	const uint64 TileSizeInBytes = GRHIGlobals.ReservedResources.TileSizeInBytes;

	// Includes the padding ordinary buffers get, so views see the same layout.
	uint32 AllocSize = 0;
	uint32 Alignment = 0;
	GetAllocationSizeAndAlignment(GetDesc().Usage, Size, AllocSize, Alignment);
	checkf(AllocSize >= Size, TEXT("Reserved buffer '%s' of %u bytes overflows 32 bits once padded."), *GetName().ToString(), Size);

	const uint64 VirtualSize = Align(uint64(AllocSize), TileSizeInBytes);

	// FMetalBuffer and the RHI's buffer sizes are 32 bit.
	checkf(VirtualSize <= MAX_uint32,
		TEXT("Reserved buffer '%s' needs %llu bytes of address space; Metal reserved buffers must stay below 4 GB."), *GetName().ToString(), VirtualSize);
	checkf(VirtualSize <= Device.GetDevice()->maxBufferLength(),
		TEXT("Reserved buffer '%s' needs %llu bytes of address space, more than the device's maximum buffer length of %llu bytes."),
		*GetName().ToString(), VirtualSize, uint64(Device.GetDevice()->maxBufferLength()));

	ReservedData = Device.CreateReservedBuffer(VirtualSize);
	METAL_FATAL_ASSERT(ReservedData, "Failed to create a %llu byte reserved buffer", VirtualSize);

	// ReservedData owns the MTLBuffer; the wrapper doesn't release it, nor log the virtual size as allocated memory.
	FMetalBufferPtr Buffer = FMetalBufferPtr(new FMetalBuffer(ReservedData->SparseBuffer.get(), FMetalBuffer::FreePolicy::Temporary));

#if RHI_USE_RESOURCE_DEBUG_NAME
	Buffer->SetLabel(TCHAR_TO_UTF8(*GetName().ToString()));
#endif

	// With the ReservedResource flag the full virtual size is reported as reserved and uncommitted.
	SetupBackingBuffer(MoveTemp(Buffer));
}

uint64 FMetalRHIBuffer::GetReservedBufferCommittedSize() const
{
	return ReservedData ? uint64(ReservedData->NumCommittedTiles.load(std::memory_order_relaxed)) * GRHIGlobals.ReservedResources.TileSizeInBytes : 0;
}

void FMetalRHIBuffer::CommitReservedSize(FMetal4CommandQueue& Queue, uint64 CommitSizeInBytes, TArray<uint64>& OutHeapReleaseIds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMetalRHIBuffer::CommitReservedSize);
	MTL_SCOPED_AUTORELEASE_POOL;

	checkf(ReservedData, TEXT("Reserved commit for buffer '%s', which wasn't created as a reserved buffer."), *GetName().ToString());

	const uint64 TileSizeInBytes = GRHIGlobals.ReservedResources.TileSizeInBytes;
	const uint64 ClampedCommitSizeInBytes = FMath::Min(CommitSizeInBytes, ReservedData->VirtualSizeInBytes);
	const uint32 NumRequiredTiles = uint32(FMath::DivideAndRoundUp(ClampedCommitSizeInBytes, TileSizeInBytes));
	const uint32 NumPreviousTiles = ReservedData->NumCommittedTiles.load(std::memory_order_relaxed);
	uint32 NumCommittedTiles = NumPreviousTiles;

	if (NumRequiredTiles < NumCommittedTiles)
	{
		// Unmap the tail, last heap first. Heaps left with no mapped tiles go once the payload retires;
		// a partially unmapped heap keeps its unmapped tail as slack for the next grow.
		while (NumCommittedTiles > NumRequiredTiles)
		{
			check(!ReservedData->BackingHeaps.IsEmpty());
			FMetalReservedBufferData::FBackingHeap& LastHeap = ReservedData->BackingHeaps.Last();

			check(ReservedData->NumSlackTiles < LastHeap.NumTiles);
			const uint32 NumUsedTilesInHeap = LastHeap.NumTiles - ReservedData->NumSlackTiles;
			check(NumUsedTilesInHeap <= NumCommittedTiles);

			const uint32 HeapFirstTile = NumCommittedTiles - NumUsedTilesInHeap;
			const uint32 RegionBegin = FMath::Max(HeapFirstTile, NumRequiredTiles);
			const uint32 NumTilesToUnmap = NumCommittedTiles - RegionBegin;

			Queue.UpdateBufferMapping(ReservedData->SparseBuffer.get(), LastHeap.Heap.get(), MTL::SparseTextureMappingModeUnmap, RegionBegin, NumTilesToUnmap, 0);

			if (RegionBegin == HeapFirstTile)
			{
				{
					FScopeLock Lock(&ReservedData->PendingReleaseHeapsCS);
					const uint64 ReleaseId = ++ReservedData->NextHeapReleaseId;
					ReservedData->PendingReleaseHeaps.Add({ MoveTemp(LastHeap.Heap), LastHeap.NumTiles, ReleaseId });
					OutHeapReleaseIds.Add(ReleaseId);
				}
				ReservedData->BackingHeaps.Pop(EAllowShrinking::No);
				ReservedData->NumSlackTiles = 0;
			}
			else
			{
				ReservedData->NumSlackTiles += NumTilesToUnmap;
			}

			NumCommittedTiles = RegionBegin;
		}

		Queue.FlushPendingReservedUnmaps();
	}
	else if (NumRequiredTiles > NumCommittedTiles)
	{
		const uint32 MaxTilesPerHeap = Device.GetMaxTilesPerReservedBackingHeap();

		// Fill the slack in the last heap, then take back heaps still pending release, then add heaps sized to what is still needed
		while (NumCommittedTiles < NumRequiredTiles)
		{
			const uint32 NumRemainingTiles = NumRequiredTiles - NumCommittedTiles;

			uint32 NumTilesToMap = 0;
			uint32 HeapOffsetInTiles = 0;
			if (ReservedData->NumSlackTiles > 0)
			{
				const FMetalReservedBufferData::FBackingHeap& LastHeap = ReservedData->BackingHeaps.Last();
				NumTilesToMap = FMath::Min(ReservedData->NumSlackTiles, NumRemainingTiles);
				HeapOffsetInTiles = LastHeap.NumTiles - ReservedData->NumSlackTiles;
				ReservedData->NumSlackTiles -= NumTilesToMap;
			}
			else
			{
				FMetalReservedBufferData::FPendingReleaseHeap ReusedHeap;
				{
					FScopeLock Lock(&ReservedData->PendingReleaseHeapsCS);
					if (!ReservedData->PendingReleaseHeaps.IsEmpty())
					{
						ReusedHeap = ReservedData->PendingReleaseHeaps.Pop(EAllowShrinking::No);
					}
				}

				FMetalReservedBufferData::FBackingHeap& NewHeap = ReservedData->BackingHeaps.AddDefaulted_GetRef();
				if (ReusedHeap.Heap)
				{
					NumTilesToMap = FMath::Min(ReusedHeap.NumTiles, NumRemainingTiles);
					NewHeap.Heap = MoveTemp(ReusedHeap.Heap);
					NewHeap.NumTiles = ReusedHeap.NumTiles;
					ReservedData->NumSlackTiles = ReusedHeap.NumTiles - NumTilesToMap;
				}
				else
				{
					NumTilesToMap = FMath::Min(MaxTilesPerHeap, NumRemainingTiles);
					NewHeap.Heap = Device.CreateReservedBackingHeap(NumTilesToMap);
					NewHeap.NumTiles = NumTilesToMap;
				}
			}

			Queue.UpdateBufferMapping(ReservedData->SparseBuffer.get(), ReservedData->BackingHeaps.Last().Heap.get(), MTL::SparseTextureMappingModeMap, NumCommittedTiles, NumTilesToMap, HeapOffsetInTiles);

			NumCommittedTiles += NumTilesToMap;
		}
	}

	check(NumCommittedTiles == NumRequiredTiles);

	if (NumCommittedTiles != NumPreviousTiles)
	{
		ReservedData->NumCommittedTiles.store(NumCommittedTiles, std::memory_order_relaxed);

		const bool bCommitting = NumCommittedTiles > NumPreviousTiles;
		const uint32 NumChangedTiles = bCommitting ? NumCommittedTiles - NumPreviousTiles : NumPreviousTiles - NumCommittedTiles;
		UE::RHICore::UpdateReservedResourceStatsOnCommit(int64(NumChangedTiles) * TileSizeInBytes, true /* bBuffer */, bCommitting);
	}
}

void FMetalRHIBuffer::ReleaseRetiredReservedHeaps(TConstArrayView<uint64> HeapReleaseIds)
{
	if (HeapReleaseIds.IsEmpty())
	{
		return;
	}

	// The commit holds a reference to the buffer, so its reserved data is still alive.
	check(ReservedData);

	// The pending residency change keeps each heap alive until the queue applies it.
	FMetalCommandQueueBase& ResidencyQueue = Device.GetReservedResourceResidencyQueue();

	FScopeLock Lock(&ReservedData->PendingReleaseHeapsCS);
	for (const uint64 ReleaseId : HeapReleaseIds)
	{
		const int32 Index = ReservedData->PendingReleaseHeaps.IndexOfByPredicate([ReleaseId](const FMetalReservedBufferData::FPendingReleaseHeap& Pending)
		{
			return Pending.ReleaseId == ReleaseId;
		});

		// Not pending any more: a grow took the heap back.
		if (Index != INDEX_NONE)
		{
			ResidencyQueue.RemoveResidencyDeferred(ReservedData->PendingReleaseHeaps[Index].Heap.get());
			ReservedData->PendingReleaseHeaps.RemoveAtSwap(Index, EAllowShrinking::No);
		}
	}
}

void FMetalRHIBuffer::SetupWriteLockBuffer(FRHICommandListBase& RHICmdList, FMetalBufferPtr&& InBuffer, uint32 WriteOffset, uint32 WriteSize)
{
	checkf(!PlacementHeap, TEXT("Cannot orphan-on-write a transient, heap-placed buffer."));
	checkf(!IsReservedBuffer(), TEXT("Cannot orphan-on-write reserved buffer '%s': its committed tiles belong to its MTLBuffer."), *GetName().ToString());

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

	// Also reached through GetCurrentBuffer() after ReleaseOwnership.
	checkf(!IsReservedBuffer(), TEXT("Reserved buffer '%s' can't be given a new backing store: its committed tiles belong to its MTLBuffer."), *GetName().ToString());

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
		checkf(!IsReservedBuffer(), TEXT("Reserved buffer '%s' can't be given a new backing store."), *GetName().ToString());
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

		// A reserved buffer's virtual size was never counted in MemAlloc.
		if (!IsReservedBuffer())
		{
			METAL_INC_DWORD_STAT_BY(MemFreed, CurrentBuffer->GetLength(), GetUsage());
		}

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

	// Placement-heap buffers belong to a transient heap, not a pool; reserved buffers own their sparse MTLBuffer.
	const bool bHasPlacementHeap = PlacementHeap != nullptr;

	if (bInvalidBuffer || bHasPlacementHeap || IsReservedBuffer())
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

	if (IsReservedBuffer())
	{
		return LockReservedBuffer(RHICmdList, InLockMode, Offset, InSize);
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
	if (IsReservedBuffer())
	{
		UnlockReservedBuffer(RHICmdList);
		return;
	}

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

	if (IsReservedBuffer())
	{
		RHICmdList.EnqueueLambda(
			[this, InTransferBuffer = MoveTemp(InTransferBuffer), UploadOffset, UploadSize](FRHICommandListBase& RHICmdList) mutable
			{
				CopyToReservedBuffer(RHICmdList, MoveTemp(InTransferBuffer), UploadOffset, UploadSize);
			});
		return;
	}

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

// A reserved buffer is never renamed, so a lock rounded up to the 4-byte blit granularity would overwrite its neighbours.
// InSize 0 locks the rest of the buffer.
void FMetalRHIBuffer::CheckReservedLockRange(uint32 Offset, uint32 InSize) const
{
	// Rounding up a lock that runs to the logical end only touches the alignment padding, as for CheckWriteLockRange.
	const bool bLockEndsAtBufferEnd = InSize == 0 || Offset + InSize == GetSize();
	if (GetBlitCompatibleSize(Offset) != Offset || (GetBlitCompatibleSize(InSize) != InSize && !bLockEndsAtBufferEnd))
	{
		UE_LOGF(LogMetal, Fatal, "Lock of reserved buffer '%ls' at offset %u, size %u: Metal reserved buffer locks need an offset and size that are multiples of 4 bytes.",
			*GetName().ToString(), Offset, InSize);
	}
}

void* FMetalRHIBuffer::LockReservedBuffer(FRHICommandListBase& RHICmdList, EResourceLockMode InLockMode, uint32 Offset, uint32 InSize)
{
	// Never renamed: a write lock stages the data and copies it in, in order with the command list; a read lock copies
	// it out. Unmapped tiles drop writes and read as zero.
	const uint32 BufferLength = CurrentBuffer->GetLength();
	checkf(Offset < BufferLength, TEXT("Lock offset %u is outside reserved buffer '%s' (%u bytes)."), Offset, *GetName().ToString(), BufferLength);
	CheckReservedLockRange(Offset, InSize);

	const uint32 RequestedSize = InSize ? InSize : BufferLength - Offset;
	const uint32 CopySize = FMath::Min(GetBlitCompatibleSize(RequestedSize), BufferLength - Offset);

	if (InLockMode == RLM_WriteOnly)
	{
		TransferBuffer = Device.GetTransferAllocator()->Allocate(CopySize);
	}
	else
	{
		check(InLockMode == RLM_ReadOnly);
		SCOPE_CYCLE_COUNTER(STAT_MetalBufferPageOffTime);

		AllocTransferBuffer(true, CopySize, RLM_WriteOnly);

		FRHICommandListImmediate& ImmediateCmdList = RHICmdList.GetAsImmediate();
		ImmediateCmdList.EnqueueLambda([Source = CurrentBuffer, Destination = TransferBuffer, Offset, CopySize](FRHICommandListBase& ExecutingCmdList)
		{
			// Locks aren't RHI transitions, so nothing else orders the copy after earlier writes in the same encoder.
			// ResourceAlias: sparse buffer accesses need it to stay coherent with the tile mappings.
			FMetalRHICommandContext& Context = FMetalRHICommandContext::Get(ExecutingCmdList);
			Context.EmitConsumerBarrier(MTL::StageAll, MTL::StageBlit, /*bResourceAlias=*/true);
			Context.SetIntraPassBarrier(MTL::StageDispatch | MTL::StageBlit | MTL::StageAccelerationStructure, MTL::StageBlit, /*bResourceAlias=*/true);
			Context.CopyFromBufferToBuffer(Source, Offset, Destination, 0, CopySize);
		});
		ImmediateCmdList.SubmitAndBlockUntilGPUIdle();
	}

	check(TransferBuffer && TransferBuffer->GetLength() >= CopySize);

	LockOffset = Offset;
	LockSize = CopySize;
	CurrentLockMode = InLockMode;

	return TransferBuffer->Contents();
}

void FMetalRHIBuffer::UnlockReservedBuffer(FRHICommandListBase& RHICmdList)
{
	check(TransferBuffer && LockSize > 0);

	if (CurrentLockMode == RLM_WriteOnly)
	{
		CopyToReservedBuffer(RHICmdList, MoveTemp(TransferBuffer), LockOffset, LockSize);
	}
	else
	{
		check(CurrentLockMode == RLM_ReadOnly);
		FMetalDynamicRHI::Get().DeferredDelete(TransferBuffer);
	}

	TransferBuffer = nullptr;
	CurrentLockMode = RLM_Num;
	LockSize = 0;
	LockOffset = 0;
}

void FMetalRHIBuffer::CopyToReservedBuffer(FRHICommandListBase& RHICmdList, FMetalBufferPtr&& InTransferBuffer, uint32 DestinationOffset, uint32 CopySize)
{
	check(IsReservedBuffer());
	checkf(GetBlitCompatibleSize(DestinationOffset) == DestinationOffset, TEXT("Write offset %u of reserved buffer '%s' must be blit aligned."), DestinationOffset, *GetName().ToString());
	checkf(uint64(DestinationOffset) + CopySize <= CurrentBuffer->GetLength(), TEXT("Write of %u bytes at offset %u is outside reserved buffer '%s'."), CopySize, DestinationOffset, *GetName().ToString());

	// Not through the upload context: its copies run before the command list's own work, so they could land ahead of
	// the commit that maps the destination tiles, or ahead of earlier GPU work that still reads the old data.
	FMetalRHICommandContext& Context = FMetalRHICommandContext::Get(RHICmdList);
	checkf(!Context.IsInsideRenderPass(), TEXT("Reserved buffer '%s' can't be written by an unlock inside a render pass."), *GetName().ToString());

	// Unlocks aren't transitions and the buffer isn't renamed, so order the copy both ways, within and across encoders.
	// ResourceAlias keeps sparse buffer accesses coherent with the tile mappings.
	constexpr MTL::Stages EncoderStages = MTL::StageDispatch | MTL::StageBlit | MTL::StageAccelerationStructure;
	Context.EmitConsumerBarrier(MTL::StageAll, MTL::StageBlit, /*bResourceAlias=*/true);
	Context.SetIntraPassBarrier(EncoderStages, MTL::StageBlit, /*bResourceAlias=*/true);
	Context.CopyFromBufferToBuffer(InTransferBuffer, 0, CurrentBuffer, DestinationOffset, CopySize);
	Context.SetIntraPassBarrier(MTL::StageBlit, EncoderStages, /*bResourceAlias=*/true);
	Context.EmitProducerBarrier(MTL::StageBlit, MTL::StageAll, /*bResourceAlias=*/true);
	FMetalDynamicRHI::Get().DeferredDelete(MoveTemp(InTransferBuffer));
}

void FMetalRHIBuffer::TakeOwnership(FMetalRHIBuffer& Other)
{
    check(Other.CurrentLockMode == RLM_Num);
	checkf(!IsReservedBuffer() && !Other.IsReservedBuffer(),
		TEXT("Reserved buffers ('%s', '%s') can't be replaced with RHIReplaceResources: commits in flight refer to their sparse MTLBuffer."), *GetName().ToString(), *Other.GetName().ToString());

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
	// The destructor releases ReservedData first.
	checkf(!IsReservedBuffer(), TEXT("Reserved buffer '%s' can't be released with RHIReplaceResources: commits in flight refer to its sparse MTLBuffer."), *GetName().ToString());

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

	// Callers should check GRHIGlobals.ReservedResources.Supported. Without the flag the buffer is fully backed and its
	// memory is counted as ordinary buffer memory rather than uncommitted reserved memory.
	if (EnumHasAnyFlags(CreateDesc.Usage, EBufferUsageFlags::ReservedResource) && !GRHIGlobals.ReservedResources.Supported)
	{
		ensureMsgf(false, TEXT("Reserved buffer '%s' requested without reserved resource support; creating it fully backed."), CreateDesc.DebugName ? CreateDesc.DebugName : TEXT(""));
		EnumRemoveFlags(CreateDesc.Usage, EBufferUsageFlags::ReservedResource);
	}

	// Acceleration structure buffers are MTLAccelerationStructures, not buffers, so they can't be sparse; they are fully backed.
	if (EnumHasAllFlags(CreateDesc.Usage, EBufferUsageFlags::AccelerationStructure | EBufferUsageFlags::ReservedResource))
	{
		EnumRemoveFlags(CreateDesc.Usage, EBufferUsageFlags::ReservedResource);
	}

	// No life-time usage information? Enforce Dynamic, except for reserved buffers, which are never renamed.
	if (!EnumHasAnyFlags(CreateDesc.Usage, EBufferUsageFlags::Static | EBufferUsageFlags::Dynamic | EBufferUsageFlags::Volatile | EBufferUsageFlags::NullResource))
	{
		CreateDesc.AddUsage(EnumHasAnyFlags(CreateDesc.Usage, EBufferUsageFlags::ReservedResource) ? EBufferUsageFlags::Static : EBufferUsageFlags::Dynamic);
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
				uint32 LockBytes = SizeRHI;
				uint32 TempSize = AdjustLockSize(SizeRHI, Offset, Buffer->Size);
				if (Buffer->IsReservedBuffer())
				{
					Buffer->CheckReservedLockRange(Offset, SizeRHI);
					LockBytes = SizeRHI ? SizeRHI : Buffer->GetCurrentBufferOrNull()->GetLength() - Offset;
					TempSize = GetBlitCompatibleSize(LockBytes);
				}
				FMetalBufferPtr TempBuffer = Device->GetResourceHeap().CreateBuffer(TempSize, BufferBackedLinearTextureOffsetAlignment, BUF_Dynamic, MTL::ResourceCPUCacheModeDefaultCache | MTL::ResourceStorageModeShared, true);

				Result = TempBuffer->Contents();

				GBufferLockTracker.Lock(Buffer, new FMetalRHILockBuffer(MoveTemp(TempBuffer)), Offset, LockBytes, LockMode);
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

				// A reserved lock is 4-byte aligned (CheckReservedLockRange) and may cover the padding up to the backing length.
				const uint32 UploadSize = Buffer->IsReservedBuffer()
					? FMath::Min(GetBlitCompatibleSize(Params.BufferSize), Buffer->GetCurrentBufferOrNull()->GetLength() - Params.Offset)
					: WriteSize;
				Buffer->UploadTransferBuffer(RHICmdList, MoveTemp(LockBuffer->Buffer), Params.Offset, UploadSize);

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
	// A reserved buffer's MTLBuffer was never logged: its length is virtual, and its backing heaps are logged as they are created.
	if (CurrentBuffer && !IsReservedBuffer())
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

// MTL::Buffer::newTexture() on a placement sparse buffer returns nil unless the texture declares the buffer's sparse page
// size. The view then follows the buffer's mappings: it reads zero and drops writes over unmapped tiles.
void FMetalRHIBuffer::SetupTypedViewDescriptor(MTL::TextureDescriptor* Desc) const
{
	if (IsReservedBuffer())
	{
		Desc->setPlacementSparsePageSize(MTL::SparsePageSize64);
	}
}
