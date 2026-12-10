// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RHIDescriptorRange.h"
#include "RHIDescriptorAllocator.h"
#include "VulkanResources.h"

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING

// Owns a contiguous range of bindless descriptors, rewritten when a slot's resource is renamed.
// Like the views, all descriptor writes happen on the RHI timeline, so no locking is needed.
class FVulkanDescriptorRange final : public FRHIDescriptorRange
{
public:
	// Invalid range, used as the fallback when allocation fails.
	FVulkanDescriptorRange();
	FVulkanDescriptorRange(FVulkanDevice& InDevice, const FRHIDescriptorRangeDesc& InDesc, TConstArrayView<FRHIDescriptorResource> InResources, FRHIDescriptorAllocation InAllocation);
	virtual ~FVulkanDescriptorRange();

	virtual FRHIDescriptorRangeShaderData GetShaderData() const override;

	// Writes immediately, since a newly allocated range is not in use by the GPU yet.
	void InitializeDescriptors();

	// The slots may be in use by the GPU, so the writes go through the queued update path.
	void UpdateResources(const FVulkanContextArray& Contexts, uint32 FirstResourceIndex, TConstArrayView<FRHIDescriptorResource> NewResources);

private:
	// Mirrors FD3D12DescriptorRange::FSlotListener: one listener per slot, so a resource can be in any number of slots.
	struct FSlotListener final : public FVulkanResourceRenameListener
	{
		FSlotListener(FVulkanDescriptorRange* InRange, int32 InIndex)
			: Range(InRange)
			, Index(InIndex)
		{
		}

		virtual void ResourceRenamed(const FVulkanContextArray& Contexts, FVulkanViewableResource* RenamedResource) override
		{
			Range->WriteSlotDescriptor(Index, Contexts, false);
		}

		FVulkanDescriptorRange* Range;
		int32 Index;
	};

	// Returns nullptr for an empty slot.
	FVulkanViewableResource* GetSlotResource(int32 Index) const;

	void WriteSlotDescriptor(int32 Index, const FVulkanContextArray& Contexts, bool bImmediateUpdate);

	FVulkanDevice* Device = nullptr;
	FRHIDescriptorAllocation Allocation;

	// Descriptor buffers reference image views, descriptor heaps don't need them. VK_NULL_HANDLE when unused.
	TArray<VkImageView> SlotImageViews;

	// Sized to Desc.Count and never resized, since the resources hold pointers to the listeners.
	TArray<FSlotListener> SlotListeners;
};

template<>
struct TVulkanResourceTraits<FRHIDescriptorRange>
{
	using TConcreteType = FVulkanDescriptorRange;
};

#endif // PLATFORM_SUPPORTS_BINDLESS_RENDERING
