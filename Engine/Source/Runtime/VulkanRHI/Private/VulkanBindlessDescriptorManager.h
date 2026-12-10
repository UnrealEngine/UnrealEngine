// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StaticArray.h"
#include "RHIDefinitions.h"
#include "RHIPipeline.h"
#include "VulkanCommon.h"
#include "VulkanMemory.h"
#include "VulkanThirdParty.h"
#include "RHIDescriptorAllocator.h"
#include "Templates/Function.h"

class FVulkanDevice;
class FVulkanBuffer;
class FVulkanCommandListContext;

// Descriptor writes queued on a context by GPU-timeline updates, recorded as one batch of copies by FlushPendingDescriptorUpdates.
struct FVulkanPendingDescriptorUpdates
{
	struct FHeapUpdates
	{
		TArray<uint32> ByteOffsets;
		TArray<uint8> Descriptors;

		void Add(uint32 ByteOffset, TConstArrayView<uint8> Descriptor)
		{
			ByteOffsets.Add(ByteOffset);
			Descriptors.Append(Descriptor);
		}

		void Reset()
		{
			ByteOffsets.Reset();
			Descriptors.Reset();
		}
	};

	FHeapUpdates Samplers;
	FHeapUpdates Resources;

	bool IsEmpty() const
	{
		return Samplers.ByteOffsets.IsEmpty() && Resources.ByteOffsets.IsEmpty();
	}

	void Reset()
	{
		Samplers.Reset();
		Resources.Reset();
	}
};

// Manager for resource descriptors used in bindless rendering.
class FVulkanBindlessDescriptorManager
{
public:
	enum class EBindlessType : uint8
	{
		DescriptorHeap,
		DescriptorBuffer,
		Disabled
	};

	enum class EPushConstantRangeType : uint8
	{
		StaticUniformBuffers,

		Count
	};

	static constexpr uint32 RequiredPushDataSize = 256u;
	static uint32 GetBindingPushDataOffset(EShaderFrequency Frequency, uint32 BindingIndex);

	FVulkanBindlessDescriptorManager(FVulkanDevice& InDevice);
	~FVulkanBindlessDescriptorManager();

	void Init();
	void Deinit();

	FRHIDescriptorHandle AllocateDescriptor(ERHIDescriptorType DescriptorType);
	TOptional<FRHIDescriptorAllocation> AllocateDescriptors(ERHIDescriptorTypeMask TypeMask, uint32 DescriptorCount);
	void FreeDescriptor(FRHIDescriptorHandle DescriptorHandle);
	void FreeDescriptors(FRHIDescriptorAllocation Allocation, ERHIDescriptorTypeMask TypeMask);

	// Zeroes the descriptor. Shaders must not access it until it is written again.
	void ClearDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, bool bImmediateUpdate = true);

	// Descriptor Heap update functions
	void UpdateDescriptor(FRHIDescriptorHandle DescriptorHandle, const VkSamplerCreateInfo& SamplerCreateInfo);
	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, const VkImageDescriptorInfoEXT& ImageDescriptorInfo, bool bImmediateUpdate = true)
	{
		check(DescriptorHandle.GetType() == ERHIDescriptorType::TextureSRV || DescriptorHandle.GetType() == ERHIDescriptorType::TextureUAV);
		UpdateDescriptorInternal(Contexts, DescriptorHandle, VkResourceDescriptorDataEXT{ .pImage = &ImageDescriptorInfo }, bImmediateUpdate);
	}
	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, const VkTexelBufferDescriptorInfoEXT& TexelBufferDescriptorInfo, bool bImmediateUpdate = true)
	{
		check(DescriptorHandle.GetType() == ERHIDescriptorType::TypedBufferSRV || DescriptorHandle.GetType() == ERHIDescriptorType::TypedBufferUAV);
		UpdateDescriptorInternal(Contexts, DescriptorHandle, VkResourceDescriptorDataEXT{ .pTexelBuffer = &TexelBufferDescriptorInfo }, bImmediateUpdate);
	}
	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, const VkDeviceAddressRangeEXT& DeviceAddressRange, bool bImmediateUpdate = true)
	{
		check(DescriptorHandle.GetType() == ERHIDescriptorType::CBV || DescriptorHandle.GetType() == ERHIDescriptorType::BufferSRV ||DescriptorHandle.GetType() == ERHIDescriptorType::BufferUAV || DescriptorHandle.GetType() == ERHIDescriptorType::AccelerationStructure);
		UpdateDescriptorInternal(Contexts, DescriptorHandle, VkResourceDescriptorDataEXT{ .pAddressRange = &DeviceAddressRange }, bImmediateUpdate);
	}

	// Records the context's queued descriptor writes on its pipe's memory. Must be called outside a render pass.
	void FlushPendingDescriptorUpdates(FVulkanCommandListContext& Context, FVulkanPendingDescriptorUpdates& PendingDescriptorUpdates);

	// Descriptor Buffer functions
	void BindDescriptorBuffers(VkCommandBuffer CommandBuffer, VkPipelineStageFlags SupportedStages, ERHIPipeline Pipeline);
	void UpdateDescriptor(FRHIDescriptorHandle DescriptorHandle, VkSampler VulkanSampler);
	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkImageView VulkanImage, bool bIsDepthStencil, bool bImmediateUpdate = true);
	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkBuffer VulkanBuffer, VkDeviceSize BufferOffset, VkDeviceSize BufferSize, bool bImmediateUpdate = true);
	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkDeviceAddress BufferAddress, VkDeviceSize BufferSize, bool bImmediateUpdate = true);
	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, const VkBufferViewCreateInfo& ViewInfo, bool bImmediateUpdate = true);
	void UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkAccelerationStructureKHR AccelerationStructure, bool bImmediateUpdate = true);
	void RegisterUniformBuffers(FVulkanCommandListContext& Context, VkShaderStageFlags StageFlags, TConstArrayView<VkWriteDescriptorSet> UBDescriptors);

	TConstArrayView<VkDescriptorSetAndBindingMappingEXT> GetBindingMappings(EShaderFrequency Frequency, bool bHasGlobals) const;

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
		return UseDescriptorBuffers() ? VK_PIPELINE_CREATE_2_DESCRIPTOR_BUFFER_BIT_EXT :
			   UseDescriptorHeaps() ? VK_PIPELINE_CREATE_2_DESCRIPTOR_HEAP_BIT_EXT : 0ull;
	}

	VkPipelineLayout GetPipelineLayout() const
	{
		return UseDescriptorBuffers() ? BindlessPipelineLayout : nullptr;
	}

	// Returns descriptor set layouts for a single stage
	TConstArrayView<VkDescriptorSetLayout> GetDescriptorSetLayouts() const
	{
		return UseDescriptorBuffers() ? BindlessDescriptorSetLayouts : TConstArrayView<VkDescriptorSetLayout>();
	}

	TConstArrayView<VkPushConstantRange> GetPushConstantRanges() const
	{
		return UseDescriptorBuffers() ? PushConstantRanges : TConstArrayView<VkPushConstantRange>();
	}

	bool UseDescriptorHeaps() const
	{
		return BindlessType == EBindlessType::DescriptorHeap;
	}

	bool UseDescriptorBuffers() const
	{
		return BindlessType == EBindlessType::DescriptorBuffer;
	}

	const VkBindHeapInfoEXT& GetSamplerBindHeapInfo(ERHIPipeline Pipeline) const
	{
		return Pipes[Pipeline].SamplerBindHeapInfo;
	}

	const VkBindHeapInfoEXT& GetResourceBindHeapInfo(ERHIPipeline Pipeline) const
	{
		return Pipes[Pipeline].ResourceBindHeapInfo;
	}


	bool SupportsBindlessAccelerationStructures() const;

private:
	FVulkanDevice& Device;

	ERHIBindlessConfiguration Configuration{};

	ERHIPipeline ConfiguredPipelines = ERHIPipeline::None;

	EBindlessType BindlessType = EBindlessType::Disabled;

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

		FRHIHeapDescriptorAllocator* Allocator = nullptr;

		uint32 DescriptorSize = 0;

		// Descriptor Buffer specific
		TArray<VkDescriptorType, TInlineAllocator<2>> DescriptorTypes;
		VkDescriptorSetLayout DescriptorSetLayout = VK_NULL_HANDLE;
		uint32 DescriptorCapacity = 0;
		uint8* CPUDescriptorMemory = nullptr;
	};
	BindlessSetState SamplerState;
	BindlessSetState ResourceState;

	BindlessSetState& GetBindlessState(ERHIDescriptorType RHIDescriptorType);
	BindlessSetState& GetBindlessState(ERHIDescriptorTypeMask TypeMask);

	struct FDescriptorMemory
	{
		VkBuffer BufferHandle = VK_NULL_HANDLE;
		VkDeviceMemory MemoryHandle = VK_NULL_HANDLE;
		uint8* MappedPointer = nullptr;
		VkDeviceAddress Address = 0;
	};

	// Each pipe reads its own copy of the descriptor memory, so a GPU-timeline update lands at the same point in every pipe's stream.
	struct FPipe
	{
		FDescriptorMemory SamplerMemory;
		FDescriptorMemory ResourceMemory;

		// Descriptor Heap specific
		VkBindHeapInfoEXT SamplerBindHeapInfo{};
		VkBindHeapInfoEXT ResourceBindHeapInfo{};

		// Descriptor Buffer specific
		// One binding for each bindless set, followed by the binding of the push descriptor buffer when there is one
		TStaticArray<VkDescriptorBufferBindingInfoEXT, VulkanBindless::NumBindlessSets + 1> BufferBindingInfo;
		// Buffer dedicated to push descriptors, only created when the implementation needs a buffer to back them
		FDescriptorMemory PushDescriptorMemory;
		VkDescriptorBufferBindingPushDescriptorBufferHandleEXT PushDescriptorBufferHandle{};
	};
	TRHIPipelineArray<FPipe> Pipes;

	FDescriptorMemory& GetPipeMemory(ERHIPipeline Pipeline, const BindlessSetState& State)
	{
		return (&State == &SamplerState) ? Pipes[Pipeline].SamplerMemory : Pipes[Pipeline].ResourceMemory;
	}

	FVulkanPendingDescriptorUpdates::FHeapUpdates& GetPendingHeapUpdates(FVulkanPendingDescriptorUpdates& PendingDescriptorUpdates, const BindlessSetState& State)
	{
		return (&State == &SamplerState) ? PendingDescriptorUpdates.Samplers : PendingDescriptorUpdates.Resources;
	}

	void AllocateDescriptorMemory(FDescriptorMemory& OutMemory, uint32 Size, VkBufferUsageFlags BufferUsageFlags);
	void AllocatePipeMemory(BindlessSetState& InOutState, uint32 Size, VkBufferUsageFlags BufferUsageFlags);

	// Writes every pipe's memory directly when immediate, otherwise queues the write on that pipe's context.
	void WriteDescriptorData(const FVulkanContextArray& Contexts, BindlessSetState& State, uint32 ByteOffset, bool bImmediateUpdate, TFunctionRef<void(uint8*)> WriteData);

	void CopyPendingDescriptors(FVulkanCommandListContext& Context, VkBuffer DstBuffer, uint32 DescriptorSize, const FVulkanPendingDescriptorUpdates::FHeapUpdates& HeapUpdates);

	// Only provides binding mappings for the Sampler and Resource Heaps
	// NOTE: Won't be necessary when our DXC supports SamplerHeapEXT / ResourceHeapEXT builtins
	TArray<VkDescriptorSetAndBindingMappingEXT> HeapOnlyBindingMappings;
	// Binding mappins where only bindless handles are used (no temporary allocation for globals)
	TArray<VkDescriptorSetAndBindingMappingEXT> GraphicsBindingMappings[SF_NumGraphicsFrequencies];
	TArray<VkDescriptorSetAndBindingMappingEXT> ComputeBindingMappings;
	// Bindings with a push address in Binding0 for the temporary allocation used for globals
	TArray<VkDescriptorSetAndBindingMappingEXT> GraphicsBindingMappingsWithPushAddr[SF_NumGraphicsFrequencies];
	TArray<VkDescriptorSetAndBindingMappingEXT> ComputeBindingMappingsWithPushAddr;

	// Descriptor Heap functions
	void InitDescriptorHeaps();
	void UpdateDescriptorInternal(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, const VkResourceDescriptorDataEXT& DescriptorData, bool bImmediateUpdate);

	// Descriptor Buffer specific values
	VkDescriptorSetLayout SingleUseUBDescriptorSetLayout = VK_NULL_HANDLE;
	uint32 NumDescriptorBufferBindings = VulkanBindless::NumBindlessSets;
	uint32_t BufferIndices[VulkanBindless::MaxNumSets];
	VkPipelineLayout BindlessPipelineLayout = VK_NULL_HANDLE;
	TStaticArray<VkDescriptorSetLayout, VulkanBindless::MaxNumSets> BindlessDescriptorSetLayouts;
	static const VkPushConstantRange PushConstantRanges[(uint8)EPushConstantRangeType::Count];

public:
	// Descriptor Buffer helper function
	struct FDescriptorBufferDescriptorSetInfos
	{
		FDescriptorBufferDescriptorSetInfos() = default;
		UE_NONCOPYABLE(FDescriptorBufferDescriptorSetInfos)

		VkDescriptorSetLayoutBinding SamplerDescriptorSetLayoutBindings;
		VkDescriptorSetLayoutBinding ResourceDescriptorSetLayoutBindings;
		VkDescriptorSetLayoutBinding UBDescriptorSetLayoutBindings[VulkanBindless::MaxUniformBuffersTotal];
		VkDescriptorBindingFlags DescriptorBindingFlags;
		VkDescriptorSetLayoutBindingFlagsCreateInfo DescriptorSetLayoutBindingFlagsCreateInfo;
		VkMutableDescriptorTypeListEXT MutableDescriptorTypeList;
		VkMutableDescriptorTypeCreateInfoEXT MutableDescriptorTypeCreateInfo;
		VkDescriptorSetLayoutCreateInfo DescriptorSetLayoutCreateInfo[VulkanBindless::MaxNumSets];
	};
	void GetDescriptorSetLayoutCreateInfo(FDescriptorBufferDescriptorSetInfos& OutInfos);

private:
	// Descriptor Buffer functions
	void InitDescriptorBuffers();
	void UpdateDescriptorInternal(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkDescriptorDataEXT DescriptorData, bool bImmediateUpdate);
};
