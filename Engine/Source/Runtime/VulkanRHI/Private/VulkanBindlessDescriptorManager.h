// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StaticArray.h"
#include "RHIDefinitions.h"
#include "VulkanCommon.h"
#include "VulkanMemory.h"
#include "VulkanThirdParty.h"
#include "RHIDescriptorAllocator.h"

class FVulkanDevice;
class FVulkanBuffer;

// Manager for resource descriptors used in bindless rendering.
class FVulkanBindlessDescriptorManager
{
public:

	enum class EPushConstantRangeType : uint8
	{
		StaticUniformBuffers,

		Count
	};

	FVulkanBindlessDescriptorManager(FVulkanDevice& InDevice);
	~FVulkanBindlessDescriptorManager();

	void Init();
	void Deinit();

	void BindDescriptorBuffers(VkCommandBuffer CommandBuffer, VkPipelineStageFlags SupportedStages);

	FRHIDescriptorHandle AllocateDescriptor(ERHIDescriptorType DescriptorType);
	TOptional<FRHIDescriptorAllocation> AllocateDescriptors(ERHIDescriptorType DescriptorType, uint32 DescriptorCount);

	FRHIDescriptorHandle AllocateDescriptor(ERHIDescriptorType DescriptorType, VkDeviceAddress BufferAddress, VkDeviceSize BufferSize);
	FRHIDescriptorHandle AllocateDescriptor(ERHIDescriptorType DescriptorType, FVulkanBuffer* Buffer, uint32 ExtraOffset);

	FRHIDescriptorHandle AllocateDescriptor(VkSampler VulkanSampler);

	void FreeDescriptor(FRHIDescriptorHandle DescriptorHandle);
	void FreeDescriptors(FRHIDescriptorAllocation Allocation, ERHIDescriptorType DescriptorType);

	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkSampler VulkanSampler);
	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkImageView VulkanImage, bool bIsDepthStencil, bool bImmediateUpdate = true);

	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkBuffer VulkanBuffer, VkDeviceSize BufferOffset, VkDeviceSize BufferSize, bool bImmediateUpdate = true);
	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkDeviceAddress BufferAddress, VkDeviceSize BufferSize, bool bImmediateUpdate = true);

	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, const VkBufferViewCreateInfo& ViewInfo, bool bImmediateUpdate = true);
	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkAccelerationStructureKHR AccelerationStructure, bool bImmediateUpdate = true);

	void RegisterUniformBuffers(FVulkanCommandListContext& Context, VkShaderStageFlags StageFlags, TConstArrayView<VkWriteDescriptorSet> UBDescriptors);

	ERHIBindlessConfiguration GetConfiguration() const
	{
		return Configuration;
	}

	bool IsSupported() const
	{
		return !IsBindlessDisabled(Configuration);
	}

	VkPipelineCreateFlagBits2 GetPipelineCreateFlag() const
	{
		return VK_PIPELINE_CREATE_2_DESCRIPTOR_BUFFER_BIT_EXT;
	}

	VkPipelineLayout GetPipelineLayout() const
	{
		return BindlessPipelineLayout;
	}

	// Returns descriptor set layouts for a single stage
	TConstArrayView<VkDescriptorSetLayout> GetDescriptorSetLayouts() const
	{
		return BindlessDescriptorSetLayouts;
	}

	static TConstArrayView<VkPushConstantRange> GetPushConstantRanges()
	{
		return PushConstantRanges;
	}

private:
	FVulkanDevice& Device;

	ERHIBindlessConfiguration Configuration{};
	ERHIPipeline              ConfiguredPipelines = ERHIPipeline::None;

	struct BindlessSetState
	{
		~BindlessSetState()
		{
			if (CPUDescriptorMemory)
			{
				FMemory::Free(CPUDescriptorMemory);
				CPUDescriptorMemory = nullptr;
			}

			if (Allocator)
			{
				delete Allocator;
				Allocator = nullptr;
			}
		}

		TArray<VkDescriptorType, TInlineAllocator<2>> DescriptorTypes;
		FRHIHeapDescriptorAllocator* Allocator = nullptr;

		VkDescriptorSetLayout DescriptorSetLayout = VK_NULL_HANDLE;

		uint32 DescriptorCapacity = 0;
		uint32 DescriptorSize = 0;

		VkBuffer BufferHandle = VK_NULL_HANDLE;
		VkDeviceMemory MemoryHandle = VK_NULL_HANDLE;
		uint8* MappedPointer = nullptr;

		uint8* CPUDescriptorMemory = nullptr;
	};
	BindlessSetState BindlessSetStates[VulkanBindless::NumBindlessSets];

	VkDescriptorSetLayout SingleUseUBDescriptorSetLayout = VK_NULL_HANDLE;

	VkDescriptorBufferBindingInfoEXT BufferBindingInfo[VulkanBindless::NumBindlessSets];
	uint32_t BufferIndices[VulkanBindless::MaxNumSets];
	VkPipelineLayout BindlessPipelineLayout = VK_NULL_HANDLE;
	TStaticArray<VkDescriptorSetLayout, VulkanBindless::MaxNumSets> BindlessDescriptorSetLayouts;
	static const VkPushConstantRange PushConstantRanges[(uint8)EPushConstantRangeType::Count];

	BindlessSetState& GetBindlessState(ERHIDescriptorType RHIDescriptorType);
	BindlessSetState& GetBindlessState(VkDescriptorType DescriptorType);

	void UpdateDescriptorInternal(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkDescriptorDataEXT DescriptorData, bool bImmediateUpdate);
};
