// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalTransientResourceAllocator.cpp: RHICore transient (RDG-aliasing) allocator backend.
=============================================================================*/

#include "MetalTransientResourceAllocator.h"
#include "MetalDynamicRHI.h"
#include "MetalCommandQueue.h"
#include "MetalDevice.h"
#include "MetalLLM.h"
#include "MetalRHIPrivate.h"

FMetalTransientHeap::FMetalTransientHeap(const FInitializer& Initializer, FMetalDevice& InDevice)
	: FRHITransientHeap(Initializer)
	, Device(InDevice)
{
	NS::SharedPtr<MTL::HeapDescriptor> HeapDesc = NS::TransferPtr(MTL::HeapDescriptor::alloc()->init());
	check(HeapDesc);

	HeapDesc->setSize(Initializer.Size);
	HeapDesc->setType(MTL::HeapTypePlacement);
	HeapDesc->setStorageMode(FMetalTransientHeap::StorageMode);
	HeapDesc->setCpuCacheMode(MTL::CPUCacheModeDefaultCache);

	HeapDesc->setHazardTrackingMode(Device.IsMetal4Device()
		? MTL::HazardTrackingModeUntracked
		: MTL::HazardTrackingModeTracked);

	Heap = NS::TransferPtr(Device.GetDevice()->newHeap(HeapDesc.get()));

	METAL_FATAL_ASSERT(Heap, TEXT("Failed to create a %llu byte transient heap."), Initializer.Size);

	Device.GetCommandQueue(EMetalQueueType::Direct).AddResidencyDeferred(Heap.get());

#if STATS || ENABLE_LOW_LEVEL_MEM_TRACKER
	MetalLLM::LogAllocHeap(Heap.get());
#endif
}

FMetalTransientHeap::~FMetalTransientHeap()
{
	if (!Heap)
	{
		return;
	}

	if (!GIsMetalInitialized)
	{
		Device.GetCommandQueue(EMetalQueueType::Direct).RemoveResidencyDeferred(Heap.get());
		return;
	}

	FMetalDynamicRHI::Get().DeferredDelete([InDevice = &Device, HeapPtr = Heap]()
	{
		FMetalCommandQueueBase& CommandQueue = InDevice->GetCommandQueue(EMetalQueueType::Direct);
		CommandQueue.RemoveResidencyDeferred(HeapPtr.get());
	});
}

FMetalTransientHeapCache* FMetalTransientHeapCache::Create(FMetalDevice& InDevice)
{
	FInitializer Initializer = FRHITransientHeapCache::FInitializer::CreateDefault();

	const MTL::SizeAndAlign BufferSizeAndAlign = InDevice.GetDevice()->heapBufferSizeAndAlign(1, FMetalTransientHeap::ResourceStorageMode);
	Initializer.HeapAlignment = FMath::Max<uint32>(FMath::RoundUpToPowerOfTwo((uint32)BufferSizeAndAlign.align), 256);

	return new FMetalTransientHeapCache(Initializer, InDevice);
}

FMetalTransientHeapCache::FMetalTransientHeapCache(const FInitializer& Initializer, FMetalDevice& InDevice)
	: FRHITransientHeapCache(Initializer)
	, Device(InDevice)
{
}

FRHITransientHeap* FMetalTransientHeapCache::CreateHeap(const FRHITransientHeap::FInitializer& HeapInitializer)
{
	return new FMetalTransientHeap(HeapInitializer, Device);
}

FMetalTransientResourceAllocator::FMetalTransientResourceAllocator(FMetalTransientHeapCache& InHeapCache)
	: FRHITransientResourceHeapAllocator(InHeapCache)
	, Device(InHeapCache.GetDevice())
{
}

FRHITransientTexture* FMetalTransientResourceAllocator::CreateTexture(const FRHITextureCreateInfo& InCreateInfo, const TCHAR* InDebugName, const FRHITransientAllocationFences& Fences)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	const FRHITextureCreateDesc CreateDesc(InCreateInfo, ERHIAccess::Discard, InDebugName);

	FMetalTextureCreateDesc MetalCreateDesc(Device, CreateDesc);

	MetalCreateDesc.Desc->setStorageMode(FMetalTransientHeap::StorageMode);
	MetalCreateDesc.Desc->setResourceOptions((MTL::ResourceOptions)(MTL::ResourceCPUCacheModeDefaultCache | FMetalTransientHeap::ResourceStorageMode));

	const FMetalTextureBufferLayout Layout = GetMetalTextureBufferLayout(Device, MetalCreateDesc);

	MTL::SizeAndAlign SizeAndAlign;
	if (Layout.IsBufferBacked())
	{
		// The surface will place a linear buffer here, not a texture. The texture is created at
		// offset 0 within it, so the heap offset has to satisfy the linear alignment as well.
		SizeAndAlign = Device.GetDevice()->heapBufferSizeAndAlign(Layout.Length, FMetalTransientHeap::ResourceStorageMode);
		SizeAndAlign.align = FMath::Max<NS::UInteger>(SizeAndAlign.align, Layout.TextureAlignment);
	}
	else
	{
		SizeAndAlign = Device.GetDevice()->heapTextureSizeAndAlign(MetalCreateDesc.Desc.get());
	}

	// Captured by reference: CreateTextureInternal runs the lambda before it returns. Copying
	// MetalCreateDesc here would clone the MTLTextureDescriptor on every request, cache hits included.
	struct FContext
	{
		FMetalDevice& Device;
		const FMetalTextureCreateDesc& MetalCreateDesc;
		const FRHITextureCreateInfo& CreateInfo;
		uint64 Size;
	};

	const FContext Context{ Device, MetalCreateDesc, InCreateInfo, SizeAndAlign.size };

	return CreateTextureInternal(InCreateInfo, InDebugName, Fences, SizeAndAlign.size, SizeAndAlign.align,
		[&Context](const FRHITransientHeap::FResourceInitializer& Initializer)
	{
		FMetalTransientHeap& Heap = static_cast<FMetalTransientHeap&>(Initializer.Heap);

		FMetalSurface* Surface = new FMetalSurface(Context.Device, Context.MetalCreateDesc, Heap.GetMetalHeap(), Initializer.Allocation.Offset);
		FRHICommandListBase& RHICmdList = FRHICommandListImmediate::Get();

		Surface->Initialize(RHICmdList);

		return new FRHITransientTexture(Surface, 0 /*GpuVirtualAddress*/, Initializer.Hash, Context.Size, ERHITransientAllocationType::Heap, Context.CreateInfo);
	});
}

FRHITransientBuffer* FMetalTransientResourceAllocator::CreateBuffer(const FRHIBufferCreateInfo& InCreateInfo, const TCHAR* InDebugName, const FRHITransientAllocationFences& Fences)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	const FRHIBufferCreateDesc CreateDesc =
		FRHIBufferCreateDesc::Create(InDebugName, InCreateInfo)
		.SetInitialState(ERHIAccess::Discard);

	checkf(!EnumHasAnyFlags(CreateDesc.Usage, BUF_Volatile), TEXT("The volatile flag is not supported for transient resources."));

	uint32 AllocSize = 0;
	uint32 Alignment = 0;

	FMetalRHIBuffer::GetAllocationSizeAndAlignment(CreateDesc.Usage, CreateDesc.Size, AllocSize, Alignment);

	const MTL::SizeAndAlign HeapSizeAndAlign = Device.GetDevice()->heapBufferSizeAndAlign(AllocSize, FMetalTransientHeap::ResourceStorageMode);

	AllocSize = FMath::Max<uint32>(AllocSize, (uint32)HeapSizeAndAlign.size);
	Alignment = FMath::Max<uint32>(Alignment, (uint32)HeapSizeAndAlign.align);

	// See CreateTexture - the lambda runs before CreateBufferInternal returns.
	struct FContext
	{
		FMetalDevice& Device;
		const FRHIBufferCreateDesc& CreateDesc;
		uint32 AllocSize;
	};

	const FContext Context{ Device, CreateDesc, AllocSize };

	return CreateBufferInternal(CreateDesc, InDebugName, Fences, AllocSize, Alignment,
		[&Context](const FRHITransientHeap::FResourceInitializer& Initializer)
	{
		FMetalTransientHeap& Heap = static_cast<FMetalTransientHeap&>(Initializer.Heap);

		FRHICommandListBase& RHICmdList = FRHICommandListImmediate::Get();
		FMetalRHIBuffer* Buffer = new FMetalRHIBuffer(RHICmdList, Context.Device, Context.CreateDesc, Heap.GetMetalHeap(), Initializer.Allocation.Offset);

		return new FRHITransientBuffer(Buffer, 0 /*GpuVirtualAddress*/, Initializer.Hash, Context.AllocSize, ERHITransientAllocationType::Heap, Context.CreateDesc);
	});
}
