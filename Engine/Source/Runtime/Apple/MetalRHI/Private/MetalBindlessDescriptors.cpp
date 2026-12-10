// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalBindlessDescriptors.cpp: Metal RHI bindless descriptor manager implementation.
=============================================================================*/

#include "MetalBindlessDescriptors.h"
#include "GlobalShader.h"
#include "PipelineStateCache.h"
#include "MetalRHIContext.h"
#include "UpdateDescriptorHandle.h"

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING

#include "MetalDevice.h"
#include "Metal3CommandEncoder.h"
#include "Metal4CommandEncoder.h"
#include "MetalDynamicRHI.h"
#include "Shaders/Types/MetalComputeShader.h"

int32 GBindlessResourceDescriptorHeapCount = 768 * 1024;
static FAutoConsoleVariableRef CVarBindlessResourceDescriptorHeapCount(
	TEXT("Metal.Bindless.ResourceDescriptorHeapCount"),
	GBindlessResourceDescriptorHeapCount,
	TEXT("Number of elements in bindless resource descriptor heap"),
	ECVF_ReadOnly
);

int32 GBindlessSamplerDescriptorHeapCount = 4 * 1024;
static FAutoConsoleVariableRef CVarBindlessSamplerDescriptorHeapCount(
	TEXT("Metal.Bindless.SamplerDescriptorHeapCount"),
	GBindlessSamplerDescriptorHeapCount,
	TEXT("Number of elements in bindless sampler descriptor heap"),
	ECVF_ReadOnly
);

static IRDescriptorTableEntry CreateDescriptor(MTL::SamplerState* SamplerState)
{
	IRDescriptorTableEntry DescriptorData{};
	IRDescriptorTableSetSampler(&DescriptorData, SamplerState, 0.0f);
	return DescriptorData;
}

static IRDescriptorTableEntry CreateDescriptor(MTL::Texture* Texture)
{
	IRDescriptorTableEntry DescriptorData{};
	IRDescriptorTableSetTexture(&DescriptorData, Texture, 0.0f, 0u);
	return DescriptorData;
}

static IRDescriptorTableEntry CreateDescriptor(FMetalBuffer* Buffer, const uint32_t ExtraOffset = 0)
{
	const uint32 Length = Buffer->GetLength();
	checkf(ExtraOffset <= Length, TEXT("Buffer descriptor offset %u is past the end of the %u byte buffer."), ExtraOffset, Length);

	IRDescriptorTableEntry DescriptorData{};
	IRDescriptorTableSetBuffer(&DescriptorData, Buffer->GetGPUAddress() + ExtraOffset, Length - ExtraOffset);
	return DescriptorData;
}

static IRDescriptorTableEntry CreateDescriptor(const FMetalResourceViewBase::FBufferView& View)
{
	IRDescriptorTableEntry DescriptorData{};
	IRDescriptorTableSetBuffer(&DescriptorData, View.Buffer->GetGPUAddress() + View.Offset, View.Size);
	return DescriptorData;
}

static IRDescriptorTableEntry CreateDescriptor(const FMetalResourceViewBase::FTextureBufferBacked& View)
{
	IRDescriptorTableEntry DescriptorData{};
	
	IRBufferView BufferView;
	BufferView.buffer = View.Buffer->GetMTLBuffer();
	BufferView.bufferOffset = View.Buffer->GetOffset() + View.Offset;
	BufferView.bufferSize = View.Size;
	BufferView.typedBuffer = true;
	BufferView.textureBufferView = View.Texture.get();
	
	uint32 Stride = GPixelFormats[View.Format].BlockBytes;
	uint32 FirstElement = View.Offset / Stride;
	uint32 NumElement = View.Size / Stride;
	
	uint64 BufferVA = View.Buffer->GetGPUAddress() + View.Offset;
	uint64_t ExtraElement = (BufferVA % 16) / Stride;
	
	BufferView.textureViewOffsetInElements = ExtraElement;
	
	IRDescriptorTableSetBufferView(&DescriptorData, &BufferView);
	
	return DescriptorData;
}

#if METAL_RHI_RAYTRACING
static IRDescriptorTableEntry CreateDescriptor(FMetalAccelerationStructure* AccelerationStructure)
{
	IRDescriptorTableEntry DescriptorData{};
	
	// We may not have an indirect argument buffer so just generate an empty descriptor
	if(AccelerationStructure->GetIndirectArgumentBuffer())
	{
		IRDescriptorTableSetAccelerationStructure(&DescriptorData, AccelerationStructure->GetIndirectArgumentBuffer()->GetGPUAddress());
	}
	return DescriptorData;
}
#endif

static IRDescriptorTableEntry CreateDescriptor(FMetalResourceViewBase* Resource)
{
	switch (Resource->GetMetalType())
	{
	case FMetalResourceViewBase::EMetalType::TextureView:
		return CreateDescriptor(Resource->GetTextureView().get());
	case FMetalResourceViewBase::EMetalType::BufferView:
		return CreateDescriptor(Resource->GetBufferView());
	case FMetalResourceViewBase::EMetalType::TextureBufferBacked:
		return CreateDescriptor(Resource->GetTextureBufferBacked());
#if METAL_RHI_RAYTRACING
	case FMetalResourceViewBase::EMetalType::AccelerationStructure:
		return CreateDescriptor(Resource->GetAccelerationStructure());
#endif
	default:
		checkNoEntry();
		return IRDescriptorTableEntry{};
	};
}

FMetalDescriptorHeap::FMetalDescriptorHeap(FMetalDevice& MetalDevice, ERHIDescriptorTypeMask InTypeMask)
	: Device(MetalDevice)
	, TypeMask(InTypeMask)
{
}

FMetalDescriptorHeap::~FMetalDescriptorHeap()
{
}

void FMetalDescriptorHeap::Init(FRHICommandListBase& RHICmdList, int32 HeapSize)
{
	const FRHIBufferCreateDesc CreateDesc =
		FRHIBufferCreateDesc::CreateStructured(TEXT("ResourceHeap"), HeapSize, 1)
		.AddUsage(EBufferUsageFlags::Dynamic | EBufferUsageFlags::KeepCPUAccessible | EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::StructuredBuffer)
		.DetermineInitialState();

	ResourceHeap = new FMetalRHIBuffer(RHICmdList, Device, CreateDesc, nullptr);
	
	Manager = new FRHIHeapDescriptorAllocator(TypeMask, HeapSize / sizeof(IRDescriptorTableEntry), {});
}

FRHIDescriptorHandle FMetalDescriptorHeap::AllocateDescriptor(ERHIDescriptorType DescriptorType)
{
	FRHIDescriptorHandle Handle = Manager->Allocate(DescriptorType);

	// Allocation fails silently when the heap is full; without this the invalid handle only surfaces
	// as an assert on the first descriptor update, far from the cause.
	const bool bIsSamplerHeap = (TypeMask == ERHIDescriptorTypeMask::Sampler);
	checkf(Handle.IsValid(), TEXT("Metal bindless %s descriptor heap exhausted (capacity %u). Increase Metal.Bindless.%s."),
		bIsSamplerHeap ? TEXT("sampler") : TEXT("resource"),
		Manager->GetCapacity(),
		bIsSamplerHeap ? TEXT("SamplerDescriptorHeapCount") : TEXT("ResourceDescriptorHeapCount"));

	return Handle;
}

FRHIDescriptorHandle FMetalDescriptorHeap::AllocateDescriptor(ERHIDescriptorType DescriptorType, IRDescriptorTableEntry DescriptorData)
{
	FRHIDescriptorHandle Handle = AllocateDescriptor(DescriptorType);
	UpdateDescriptorImmediately(Handle, DescriptorData);
	return Handle;
}

void FMetalDescriptorHeap::FreeDescriptor(FRHIDescriptorHandle DescriptorHandle)
{
	FMetalDynamicRHI::Get().DeferredDelete([this, DescriptorHandle]()
	{
		Manager->Free(DescriptorHandle);
	});
}

TOptional<FRHIDescriptorAllocation> FMetalDescriptorHeap::AllocateDescriptors(uint32 NumDescriptors)
{
	return Manager->Allocate(NumDescriptors);
}

void FMetalDescriptorHeap::FreeDescriptors(FRHIDescriptorAllocation Allocation)
{
	FMetalDynamicRHI::Get().DeferredDelete([this, Allocation]()
	{
		Manager->Free(Allocation);
	});
}

void FMetalDescriptorHeap::UpdateDescriptorImmediately(FRHIDescriptorHandle DescriptorHandle, IRDescriptorTableEntry DescriptorData)
{
	checkf(DescriptorHandle.IsValid(), TEXT("Attempting to update invalid descriptor handle!"));
	
	uint32 DescriptorIndex = DescriptorHandle.GetIndex();
	GetDescriptorMemory()[DescriptorIndex] = DescriptorData;
}

FMetalBindlessDescriptorManager::FMetalBindlessDescriptorManager(FMetalDevice& MetalDevice)
	: Device(MetalDevice)
	, StandardResources(Device, ERHIDescriptorTypeMask::Standard)
	, SamplerResources(Device, ERHIDescriptorTypeMask::Sampler)
{
}

FMetalBindlessDescriptorManager::~FMetalBindlessDescriptorManager()
{
}

void FMetalBindlessDescriptorManager::Init()
{
	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();
	
	StandardResources.Init(RHICmdList, GBindlessResourceDescriptorHeapCount * sizeof(IRDescriptorTableEntry));
	SamplerResources.Init(RHICmdList, GBindlessSamplerDescriptorHeapCount * sizeof(IRDescriptorTableEntry));

	// Add the types to the global groups
	GRHIGlobals.DescriptorTypeGroups.Emplace(StandardResources.GetTypeMask());
	GRHIGlobals.DescriptorTypeGroups.Emplace(SamplerResources.GetTypeMask());
	
	bIsSupported = true;
}

FRHIDescriptorHandle FMetalBindlessDescriptorManager::AllocateDescriptor(ERHIDescriptorType DescriptorType)
{
	if (StandardResources.HandlesAllocation(DescriptorType))
	{
		return StandardResources.AllocateDescriptor(DescriptorType);
	}
	
	if (SamplerResources.HandlesAllocation(DescriptorType))
	{
		return SamplerResources.AllocateDescriptor(DescriptorType);
	}
	
	return FRHIDescriptorHandle();
}

FRHIDescriptorHandle FMetalBindlessDescriptorManager::AllocateDescriptor(ERHIDescriptorType DescriptorType, MTL::Texture* Texture)
{
	IRDescriptorTableEntry Descriptor = CreateDescriptor(Texture);
	return StandardResources.AllocateDescriptor(DescriptorType, Descriptor);
}

FRHIDescriptorHandle FMetalBindlessDescriptorManager::AllocateDescriptor(ERHIDescriptorType DescriptorType, FMetalBuffer* Buffer, const uint32_t ExtraOffset)
{
	IRDescriptorTableEntry Descriptor = CreateDescriptor(Buffer, ExtraOffset);
	return StandardResources.AllocateDescriptor(DescriptorType, Descriptor);
}

FRHIDescriptorHandle FMetalBindlessDescriptorManager::AllocateDescriptor(MTL::SamplerState* SamplerState)
{
	IRDescriptorTableEntry Descriptor = CreateDescriptor(SamplerState);
	return SamplerResources.AllocateDescriptor(ERHIDescriptorType::Sampler, Descriptor);
}

void FMetalBindlessDescriptorManager::FreeDescriptor(FRHIDescriptorHandle DescriptorHandle)
{
	check(DescriptorHandle.IsValid());

	const ERHIDescriptorType DescriptorType = DescriptorHandle.GetType();

	if (StandardResources.HandlesAllocation(DescriptorType))
	{
		StandardResources.FreeDescriptor(DescriptorHandle);
	}
	else if (SamplerResources.HandlesAllocation(DescriptorType))
	{
		SamplerResources.FreeDescriptor(DescriptorHandle);
	}
	else
	{
		checkNoEntry();
	}
}

TOptional<FRHIDescriptorAllocation> FMetalBindlessDescriptorManager::AllocateDescriptors(ERHIDescriptorTypeMask TypeMask, uint32 NumDescriptors)
{
	if (EnumHasAllFlags(StandardResources.GetTypeMask(), TypeMask))
	{
		return StandardResources.AllocateDescriptors(NumDescriptors);
	}

	return {};
}

void FMetalBindlessDescriptorManager::FreeDescriptors(FRHIDescriptorAllocation Allocation)
{
	StandardResources.FreeDescriptors(Allocation);
}

void FMetalBindlessDescriptorManager::UpdateDescriptor(FRHICommandListBase& RHICmdList, FRHIDescriptorHandle DescriptorHandle, IRDescriptorTableEntry Descriptor, EMetalDescriptorUpdateType InUpdateType)
{
	const EMetalDescriptorUpdateType UpdateType = !GIsRHIInitialized ? EMetalDescriptorUpdateType::Immediate : InUpdateType;

	RHICmdList.EnqueueLambda([this, UpdateType, Descriptor, DescriptorHandle](FRHICommandListBase& RHICmdList)
	{
		if (UpdateType == EMetalDescriptorUpdateType::Immediate)
		{
			StandardResources.UpdateDescriptorImmediately(DescriptorHandle, Descriptor);
		}
		else
		{
			FMetalRHICommandContext& Context = FMetalRHICommandContext::Get(RHICmdList);
			Context.EnqueueDescriptorUpdate(DescriptorHandle, Descriptor);
		}
	});

	if (RHICmdList.IsTopOfPipe())
	{
		RHICmdList.RHIThreadFence(true);
	}
}

void FMetalBindlessDescriptorManager::UpdateDescriptor(FRHICommandListBase& RHICmdList, FRHIDescriptorHandle DescriptorHandle, MTL::Texture* Texture, EMetalDescriptorUpdateType UpdateType)
{
	IRDescriptorTableEntry Descriptor = CreateDescriptor(Texture);
	UpdateDescriptor(RHICmdList, DescriptorHandle, Descriptor, UpdateType);
}

void FMetalBindlessDescriptorManager::UpdateDescriptor(FRHICommandListBase& RHICmdList, FRHIDescriptorHandle DescriptorHandle, FMetalBuffer* Buffer, EMetalDescriptorUpdateType UpdateType)
{
	IRDescriptorTableEntry Descriptor = CreateDescriptor(Buffer);
	UpdateDescriptor(RHICmdList, DescriptorHandle, Descriptor, UpdateType);
}

void FMetalBindlessDescriptorManager::UpdateDescriptor(FMetalRHICommandContext* Context, FRHIDescriptorHandle DescriptorHandle, MTL::Texture* Texture, EMetalDescriptorUpdateType UpdateType)
{
	IRDescriptorTableEntry Descriptor = CreateDescriptor(Texture);

	if (Context && UpdateType != EMetalDescriptorUpdateType::Immediate)
	{
		check(GIsRHIInitialized);
		Context->EnqueueDescriptorUpdate(DescriptorHandle, Descriptor);
	}
	else
	{
		StandardResources.UpdateDescriptorImmediately(DescriptorHandle, Descriptor);
	}
}

void FMetalBindlessDescriptorManager::UpdateDescriptor(FMetalRHICommandContext* Context, FRHIDescriptorHandle DescriptorHandle, FMetalResourceViewBase* Resource, EMetalDescriptorUpdateType UpdateType)
{
	IRDescriptorTableEntry Descriptor = CreateDescriptor(Resource);

	if (Context && UpdateType != EMetalDescriptorUpdateType::Immediate)
	{
		check(GIsRHIInitialized);
		Context->EnqueueDescriptorUpdate(DescriptorHandle, Descriptor);
	}
	else
	{
		StandardResources.UpdateDescriptorImmediately(DescriptorHandle, Descriptor);
	}
}

template<typename TEnc>
void FMetalBindlessDescriptorManager::FlushPendingDescriptorUpdates(FMetalRHICommandContext& Context, TEnc& Encoder, const FMetalPendingDescriptorUpdates& PendingDescriptorUpdates)
{
	const uint32_t NumDescriptors = PendingDescriptorUpdates.Num();
	
	if (!NumDescriptors)
	{
		return;
	}
	
	FMetalDescriptorHeap* Heap = new FMetalDescriptorHeap(Device, ERHIDescriptorTypeMask::Standard);
	
	TRHICommandList_RecursiveHazardous<FMetalRHICommandContext> RHICmdList(&Context);
	Heap->Init(RHICmdList, 256);
	
	TShaderMapRef<FUpdateDescriptorHandleCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	FRHIComputeShader* ShaderRHI = ComputeShader.GetComputeShader();
	
	FMetalTempAllocator* Allocator = Device.GetUniformAllocator();
	
	// Create the two temporary buffers for descriptor entries and indices
	FMetalBufferPtr DescriptorEntriesBuffer = Allocator->Allocate(NumDescriptors * sizeof(IRDescriptorTableEntry));
	FMemory::Memcpy(DescriptorEntriesBuffer->Contents(), PendingDescriptorUpdates.Descriptors.GetData(), NumDescriptors * sizeof(IRDescriptorTableEntry));
	
	FMetalBufferPtr DescriptorIndiciesBuffer = Allocator->Allocate(NumDescriptors * sizeof(uint32));
	FMemory::Memcpy(DescriptorIndiciesBuffer->Contents(), PendingDescriptorUpdates.Indices.GetData(), NumDescriptors * sizeof(uint32));
	
	// Create descriptor handles and bind buffers to descriptor heap
	FRHIDescriptorHandle DescriptorEntriesHandle = Heap->AllocateDescriptor(ERHIDescriptorType::BufferSRV, CreateDescriptor(DescriptorEntriesBuffer.GetReference()));
	FRHIDescriptorHandle DescriptorIndicesHandle = Heap->AllocateDescriptor(ERHIDescriptorType::BufferSRV, CreateDescriptor(DescriptorIndiciesBuffer.GetReference()));
	
	FMetalRHIBuffer* DestBuffer = StandardResources.GetHeap();
	FRHIDescriptorHandle DestBufferHandle = Heap->AllocateDescriptor(ERHIDescriptorType::BufferUAV, CreateDescriptor(DestBuffer->GetCurrentBuffer().GetReference()));

	// Create a temporary uniform buffer
	uint32* UBDataPtr = reinterpret_cast<uint32*>(FMemory::Malloc(4 * sizeof(uint32)));

	UBDataPtr[0] = NumDescriptors;
	UBDataPtr[1] = DescriptorIndicesHandle.GetIndex();
	UBDataPtr[2] = DescriptorEntriesHandle.GetIndex();
	UBDataPtr[3] = DestBufferHandle.GetIndex();

	Context.GetStateCache().SetComputeShader((FMetalComputeShader*)ShaderRHI);

	FMetalRHIBuffer* Dest = StandardResources.GetHeap();

	Context.GetStateCache().CacheOrSkipResourceResidencyUpdate(DescriptorEntriesBuffer->GetMTLBuffer(), EMetalShaderStages::Compute, true, true);
	Context.GetStateCache().CacheOrSkipResourceResidencyUpdate(DescriptorIndiciesBuffer->GetMTLBuffer(), EMetalShaderStages::Compute, true, true);
	Context.GetStateCache().CacheOrSkipResourceResidencyUpdate(Dest->GetCurrentBuffer()->GetMTLBuffer(), EMetalShaderStages::Compute, false, true);

	Context.GetStateCache().SetOverriddenDescriptorHeap(Heap);

	Context.GetStateCache().IRBindPackedUniforms(EMetalShaderStages::Compute, 0, (const uint8*)UBDataPtr, 16);
	Context.GetStateCache().GetShaderParameters(EMetalShaderStages::Compute).MarkAllDirty();

	// Perform the descriptor update dispatch directly (not through RHIDispatchComputeShader)
	// to have full control over barrier handling. We must not consume barriers that were
	// set up for the user's subsequent draw/dispatch operations.
	{
		Context.BeginComputeEncoder();
		check(Encoder.IsComputeCommandEncoderActive());

		// Commit compute resources (same as PrepareToDispatch but without StateCache state pollution).
		// Internal dispatch outside the validated command stream; it binds through the overridden heap, not uniform buffers.
		Context.GetStateCache().CommitComputeResources(&Encoder, nullptr);

		// Unconditionally set PSO — bypass StateCache dedup guard since this is an internal dispatch
		// on a potentially-reused encoder where the PSO must always be explicitly set.
		// Reusing encoders can cause the PreviousComputeShader dedup guard to incorrectly skip the PSO.
		FMetalShaderPipelinePtr Pipeline = Context.GetStateCache().GetComputeShader()->GetPipeline();
		check(Pipeline);
		Encoder.SetComputePipelineState(Pipeline);

		TRefCountPtr<FMetalComputeShader> DispatchShader = Context.GetStateCache().GetComputeShader();
		check(DispatchShader);

		MTL::Size ThreadgroupCounts = MTL::Size(DispatchShader->NumThreadsX, DispatchShader->NumThreadsY, DispatchShader->NumThreadsZ);
		MTL::Size Threadgroups = MTL::Size(1, 1, 1);

		if constexpr (TEnc::bIsMetal4)
		{
			// On Metal 4, MTL4ComputeCommandEncoder runs all commands concurrently by default.
			// We need an intra-pass barrier
			MTL4::ComputeCommandEncoder* MTL4Encoder = reinterpret_cast<MTL4::ComputeCommandEncoder*>(Encoder.GetComputeCommandEncoder());
			check(MTL4Encoder);

			MTL4Encoder->barrierAfterEncoderStages(
				MTL::StageDispatch | MTL::StageBlit, // afterEncoderStages:  what already ran (the producer)
				MTL::StageDispatch,                  // beforeEncoderStages: our dispatch must wait (the consumer)
				MTL4::VisibilityOptionDevice);

			Encoder.CommitArgumentTables();
			MTL4Encoder->dispatchThreadgroups(Threadgroups, ThreadgroupCounts);

			MTL4Encoder->barrierAfterEncoderStages(
				MTL::StageDispatch,                  // afterEncoderStages:  our dispatch (the producer)
				MTL::StageDispatch | MTL::StageBlit, // beforeEncoderStages: everything after must wait (the consumer)
				MTL4::VisibilityOptionDevice);

			Encoder.EmitProducerBarrier(MTL::StageDispatch, MTL::StageAll, /*bResourceAlias=*/false);
		}
		else
		{
			Encoder.GetComputeCommandEncoder()->dispatchThreadgroups(Threadgroups, ThreadgroupCounts);

			// Metal 3: memory barrier to ensure descriptor heap writes are visible to subsequent work
			Encoder.GetComputeCommandEncoder()->memoryBarrier(MTL::BarrierScopeBuffers | MTL::BarrierScopeTextures);
		}

		Context.EndComputeEncoder();
	}

	Context.GetStateCache().SetOverriddenDescriptorHeap(nullptr);

	FMetalDynamicRHI::Get().DeferredDelete([DescriptorEntriesBuffer, DescriptorIndiciesBuffer, Heap, UBDataPtr]()
	{
		delete Heap;
		FMemory::Free(UBDataPtr);
	});
}

template void FMetalBindlessDescriptorManager::FlushPendingDescriptorUpdates<FMetal3CommandEncoder>(FMetalRHICommandContext&, FMetal3CommandEncoder&, const FMetalPendingDescriptorUpdates&);
template void FMetalBindlessDescriptorManager::FlushPendingDescriptorUpdates<FMetal4CommandEncoder>(FMetalRHICommandContext&, FMetal4CommandEncoder&, const FMetalPendingDescriptorUpdates&);

#endif //PLATFORM_SUPPORTS_BINDLESS_RENDERING
