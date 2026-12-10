// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RHIDescriptorRange.h"
#include "RHIDescriptorAllocator.h"
#include "D3D12RHICommon.h"
#include "D3D12Descriptors.h"
#include "D3D12Resources.h"

class FD3D12CommandContext;

// Owns a contiguous range of bindless descriptors, rewritten when a slot's resource is renamed.
// Like the D3D12 views, all descriptor writes happen on the RHI timeline, so no locking is needed.
class FD3D12DescriptorRange : public FRHIDescriptorRange, public FD3D12DeviceChild, public FD3D12LinkedAdapterObject<FD3D12DescriptorRange>
{
public:
	// Constructs an invalid/empty descriptor range. Used as a fallback when allocation fails.
	FD3D12DescriptorRange(FD3D12Device* InParent);
	FD3D12DescriptorRange(FD3D12Device* InParent, const FRHIDescriptorRangeDesc& InDesc, TConstArrayView<FRHIDescriptorResource> InResources, FRHIDescriptorAllocation Allocation, bool bInFirstLinkedObject);
	virtual ~FD3D12DescriptorRange();

	FRHIDescriptorRangeShaderData GetShaderData() const override;

	// Writes immediately, since a newly allocated range is not in use by the GPU yet.
	void InitializeDescriptors();

	// The slots may be in use by the GPU, so the writes go through the queued update path.
	void UpdateResources(const FD3D12ContextArray& Contexts, uint32 FirstResourceIndex, TConstArrayView<FRHIDescriptorResource> NewResources);

	// nullptr for empty slots and for null buffers (streaming placeholders), which have no underlying resource.
	TConstArrayView<FD3D12BaseShaderResource*> GetShaderResources() const
	{
		return ShaderResources;
	}

	FRHIDescriptorAllocation Allocation;

private:
	// Mirrors FRecordUpdateShaderResourceRenameListener: one listener per slot, so a resource can be in any number of slots.
	struct FSlotListener final : public FD3D12ShaderResourceRenameListener
	{
		FSlotListener(FD3D12DescriptorRange* InRange, int32 InIndex)
			: Range(InRange)
			, Index(InIndex)
		{
		}

		virtual void ResourceRenamed(const FD3D12ContextArray& Contexts, FD3D12BaseShaderResource* InRenamedResource, FD3D12ResourceLocation* InNewResourceLocation) override
		{
			Range->WriteSlotDescriptor(Index, &Contexts);
		}

		FD3D12DescriptorRange* Range;
		int32 Index;
	};

	// Returns this device's object for the resource assigned to the slot, or nullptr for an empty slot.
	FRHIViewableResource* GetSlotDeviceResource(int32 Index) const;

	void UpdateSlotShaderResource(int32 Index);

	// Contexts is null when the slot is known not to be in use by the GPU.
	void WriteSlotDescriptor(int32 Index, const FD3D12ContextArray* Contexts);

	// Descriptors are built here, then copied into the bindless heap.
	FD3D12OfflineDescriptor ScratchDescriptor;

	// Renames don't change these, so they are only refreshed when a slot is assigned.
	TArray<FD3D12BaseShaderResource*> ShaderResources;

	// Sized to Desc.Count and never resized, since the resources hold pointers to the listeners.
	TArray<FSlotListener> SlotListeners;

	// Linked objects share the first object's allocation so their shader data matches on every GPU.
	// Only the first object frees it.
	bool bFirstLinkedObject = true;
};

template<>
struct TD3D12ResourceTraits<FRHIDescriptorRange>
{
	using TConcreteType = FD3D12DescriptorRange;
};
