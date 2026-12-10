// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalBindlessDescriptors.h: Metal RHI bindless descriptor manager definitions.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
#include "MetalResources.h"
#include "MetalShaderResources.h"
#include "RHIDescriptorAllocator.h"

class FMetalDevice;

struct IRDescriptorTableEntry;

enum class EMetalDescriptorUpdateType
{
	Immediate,
	GPU,
};

struct FMetalPendingDescriptorUpdates
{
	TArray<uint32> Indices;
	TArray<IRDescriptorTableEntry> Descriptors;

	int32 Num() const
	{
		return Indices.Num();
	}

	void Add(FRHIDescriptorHandle InHandle, const IRDescriptorTableEntry& InDescriptor)
	{
		if (ensure(InHandle.IsValid()))
		{
			Indices.Emplace(InHandle.GetIndex());
			Descriptors.Emplace(InDescriptor);
		}
	}

	void Empty()
	{
		Indices.Empty();
		Descriptors.Empty();
	}
};

struct FMetalDescriptorHeap
{
	FMetalDescriptorHeap(FMetalDevice& MetalDevice, ERHIDescriptorTypeMask InTypeMask);
	~FMetalDescriptorHeap();

	void Init(FRHICommandListBase& RHICmdList, int32 HeapSize);

	FRHIDescriptorHandle AllocateDescriptor(ERHIDescriptorType DescriptorType);
	FRHIDescriptorHandle AllocateDescriptor(ERHIDescriptorType DescriptorType, IRDescriptorTableEntry DescriptorData);
	void                 FreeDescriptor(FRHIDescriptorHandle DescriptorHandle);

	// Contiguous allocation; fails when the heap is exhausted or too fragmented.
	TOptional<FRHIDescriptorAllocation> AllocateDescriptors(uint32 NumDescriptors);
	void                                FreeDescriptors(FRHIDescriptorAllocation Allocation);

	void UpdateDescriptorImmediately(FRHIDescriptorHandle DescriptorHandle, IRDescriptorTableEntry DescriptorData);
	template<typename TEnc> void BindToEncoder(TEnc* Encoder, MTL::FunctionType FunctionType, uint32 BindIndex)
	{
		if (Manager)
		{
			const uint64 HeapSize = Manager->GetCapacity() * sizeof(IRDescriptorTableEntry);

			Encoder->SetShaderBuffer(FunctionType, ResourceHeap->GetCurrentBuffer(), 0, HeapSize, BindIndex, MTL::ResourceUsageRead);
		}
	}

	ERHIDescriptorTypeMask GetTypeMask() const
	{
		return TypeMask;
	}

	bool HandlesAllocation(ERHIDescriptorType InType) const
	{
		return EnumHasAnyFlags(GetTypeMask(), RHIDescriptorTypeMaskFromType(InType));
	}

	FMetalRHIBuffer* GetHeap() const
	{
		return ResourceHeap.GetReference();
	}

private:
	IRDescriptorTableEntry* GetDescriptorMemory()
	{
		checkSlow(ResourceHeap != nullptr);
		return reinterpret_cast<IRDescriptorTableEntry*>(ResourceHeap->GetCurrentBuffer()->Contents());
	}

	FMetalDevice& Device;

	FRHIHeapDescriptorAllocator* Manager = nullptr;
	TRefCountPtr<FMetalRHIBuffer> ResourceHeap;

	const ERHIDescriptorTypeMask TypeMask;
};

class FMetalBindlessDescriptorManager
{
public:
	FMetalBindlessDescriptorManager(FMetalDevice& MetalDevice);
	~FMetalBindlessDescriptorManager();

    void Init();

	FRHIDescriptorHandle AllocateDescriptor(ERHIDescriptorType DescriptorType);
	FRHIDescriptorHandle AllocateDescriptor(ERHIDescriptorType DescriptorType, MTL::Texture* Texture);
	FRHIDescriptorHandle AllocateDescriptor(ERHIDescriptorType DescriptorType, FMetalBuffer* Buffer, const uint32_t ExtraOffset = 0);
	FRHIDescriptorHandle AllocateDescriptor(MTL::SamplerState* SamplerState);

	void FreeDescriptor(FRHIDescriptorHandle DescriptorHandle);

	// Descriptor ranges only hold resource descriptors, so they always come from the standard heap.
	TOptional<FRHIDescriptorAllocation> AllocateDescriptors(ERHIDescriptorTypeMask TypeMask, uint32 NumDescriptors);
	void                                FreeDescriptors(FRHIDescriptorAllocation Allocation);

	void UpdateDescriptor(FRHICommandListBase& RHICmdList, FRHIDescriptorHandle DescriptorHandle, IRDescriptorTableEntry Descriptor, EMetalDescriptorUpdateType UpdateType);
	void UpdateDescriptor(FRHICommandListBase& RHICmdList, FRHIDescriptorHandle DescriptorHandle, MTL::Texture* Texture, EMetalDescriptorUpdateType UpdateType);
	void UpdateDescriptor(FRHICommandListBase& RHICmdList, FRHIDescriptorHandle DescriptorHandle, FMetalBuffer* Buffer, EMetalDescriptorUpdateType UpdateType);

	void UpdateDescriptor(FMetalRHICommandContext* Context, FRHIDescriptorHandle DescriptorHandle, MTL::Texture* Texture, EMetalDescriptorUpdateType UpdateType);
	void UpdateDescriptor(FMetalRHICommandContext* Context, FRHIDescriptorHandle DescriptorHandle, FMetalResourceViewBase* Resource, EMetalDescriptorUpdateType UpdateType);

	template<typename TEnc>
	void FlushPendingDescriptorUpdates(FMetalRHICommandContext& Context, TEnc& Encoder, const FMetalPendingDescriptorUpdates& PendingDescriptorUpdates);
    template<typename TEnc> void BindDescriptorHeapsToEncoder(TEnc* Encoder, MTL::FunctionType FunctionType, EMetalShaderStages Frequency)
    {
        StandardResources.BindToEncoder(Encoder, FunctionType, kIRStandardHeapBindPoint);
        SamplerResources.BindToEncoder(Encoder, FunctionType, kIRSamplerHeapBindPoint);
    }

	FMetalRHIBuffer* GetStandardResourceHeap() 
	{
		check(StandardResources.GetHeap());
		return StandardResources.GetHeap();
	}
	
	FMetalRHIBuffer* GetSamplerResourceHeap() 
	{
		check(SamplerResources.GetHeap());
		return SamplerResources.GetHeap();
	}
	
	bool IsSupported() const
	{
		return bIsSupported;
	}

private:
	FMetalDevice& Device;
	
    FMetalDescriptorHeap StandardResources;
    FMetalDescriptorHeap SamplerResources;
	
	bool bIsSupported = false;
};

#endif
