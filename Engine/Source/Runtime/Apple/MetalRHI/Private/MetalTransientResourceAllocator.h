// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetalRHIPrivate.h"
#include "RHICoreTransientResourceAllocator.h"

class FMetalDevice;

/**
 * A single placement heap that transient resources are placed into at offsets chosen by RHICore.
 * Placement (rather than automatic) heaps are required because RHICore owns the offset allocation.
 */
class FMetalTransientHeap final : public FRHITransientHeap
{
public:
	// The heap descriptor, the size/alignment probes and every placed resource must all agree on this.
	static constexpr MTL::StorageMode StorageMode = MTL::StorageModePrivate;
	static constexpr MTL::ResourceOptions ResourceStorageMode = MTL::ResourceStorageModePrivate;

	FMetalTransientHeap(const FInitializer& Initializer, FMetalDevice& InDevice);
	virtual ~FMetalTransientHeap();

	MTL::Heap* GetMetalHeap() const { return Heap.get(); }

private:
	FMetalDevice& Device;
	MTLHeapPtr Heap;
};

/**
 * Cache of transient heaps. RHICore acquires heaps from here and forfeits them when an allocator
 * is destroyed; garbage collection of aged heaps is driven by the base class.
 */
class FMetalTransientHeapCache final : public FRHITransientHeapCache
{
public:
	static FMetalTransientHeapCache* Create(FMetalDevice& InDevice);

	FMetalDevice& GetDevice() const { return Device; }

private:
	FMetalTransientHeapCache(const FInitializer& Initializer, FMetalDevice& InDevice);

	FRHITransientHeap* CreateHeap(const FRHITransientHeap::FInitializer& Initializer) override;

	FMetalDevice& Device;
};

/**
 * Places RDG's transient resources into heaps acquired from FMetalTransientHeapCache.
 */
class FMetalTransientResourceAllocator final : public FRHITransientResourceHeapAllocator
{
public:
	FMetalTransientResourceAllocator(FMetalTransientHeapCache& InHeapCache);

	//! IRHITransientResourceAllocator overrides
	bool SupportsResourceType(ERHITransientResourceType InType) const override
	{
		switch (InType)
		{
		case ERHITransientResourceType::Texture: return true;
		case ERHITransientResourceType::Buffer:  return true;
		default: checkNoEntry(); return false;
		}
	}

	FRHITransientTexture* CreateTexture(const FRHITextureCreateInfo& InCreateInfo, const TCHAR* InDebugName, const FRHITransientAllocationFences& Fences) override;
	FRHITransientBuffer* CreateBuffer(const FRHIBufferCreateInfo& InCreateInfo, const TCHAR* InDebugName, const FRHITransientAllocationFences& Fences) override;

private:
	FMetalDevice& Device;
};
