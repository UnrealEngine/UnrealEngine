// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VulkanBindlessDescriptorManager.h"
#include "VulkanRHIPrivate.h"
#include "VulkanContext.h"
#include "VulkanDevice.h"
#include "RHICore.h"
#include "RHIStrings.h"

int32 GVulkanBindlessMaxSamplerDescriptorCount = 2048;
static FAutoConsoleVariableRef CVarVulkanBindlessMaxSamplerDescriptorCount(
	TEXT("r.Vulkan.Bindless.MaxSamplerDescriptorCount"),
	GVulkanBindlessMaxSamplerDescriptorCount,
	TEXT("Maximum bindless sampler descriptor count"),
	ECVF_ReadOnly
);

int32 GVulkanBindlessMaxResourceDescriptorCount = 768 * 1024;
static FAutoConsoleVariableRef CVarVulkanBindlessMaxResourceDescriptorCount(
	TEXT("r.Vulkan.Bindless.MaxResourceDescriptorCount"),
	GVulkanBindlessMaxResourceDescriptorCount,
	TEXT("Maximum bindless resource descriptor count"),
	ECVF_ReadOnly
);

int32 GVulkanBindlessPreferredExtension = 1;
static FAutoConsoleVariableRef CVarVulkanBindlessPreferredExtension(
	TEXT("r.Vulkan.Bindless.PreferredExtension"),
	GVulkanBindlessPreferredExtension,
	TEXT("Preferred extension to use for bindless:\n")
	TEXT("0: VK_EXT_descriptor_buffer\n")
	TEXT("1: VK_EXT_descriptor_heap (default)\n"),
	ECVF_ReadOnly
);


DECLARE_STATS_GROUP(TEXT("Vulkan Bindless"), STATGROUP_VulkanBindless, STATCAT_Advanced);

DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Sampler Descriptors Allocated"),               STAT_VulkanBindlessSamplerDescriptorsAllocated,               STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("SampledImage Descriptors Allocated"),          STAT_VulkanBindlessSampledImageDescriptorsAllocated,          STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("StorageImage Descriptors Allocated"),          STAT_VulkanBindlessStorageImageDescriptorsAllocated,          STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("UniformTexelBuffer Descriptors Allocated"),    STAT_VulkanBindlessUniformTexelBufferDescriptorsAllocated,    STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("StorageTexelBuffer Descriptors Allocated"),    STAT_VulkanBindlessStorageTexelBufferDescriptorsAllocated,    STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("UniformBuffer Descriptors Allocated"),         STAT_VulkanBindlessUniformBufferDescriptorsAllocated,         STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("StorageBuffer Descriptors Allocated"),         STAT_VulkanBindlessStorageBufferDescriptorsAllocated,         STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("AccelerationStructure Descriptors Allocated"), STAT_VulkanBindlessAccelerationStructureDescriptorsAllocated, STATGROUP_VulkanBindless);

DECLARE_DWORD_COUNTER_STAT(TEXT("Write Per Frame"), STAT_VulkanBindlessWritePerFrame, STATGROUP_VulkanBindless);

static TStatId GetStatForDescriptorType(ERHIDescriptorType DescriptorType)
{
	switch (DescriptorType)
	{
	case ERHIDescriptorType::Sampler:               return GET_STATID(STAT_VulkanBindlessSamplerDescriptorsAllocated);
	case ERHIDescriptorType::TextureSRV:            return GET_STATID(STAT_VulkanBindlessSampledImageDescriptorsAllocated);
	case ERHIDescriptorType::TextureUAV:            return GET_STATID(STAT_VulkanBindlessStorageImageDescriptorsAllocated);
	case ERHIDescriptorType::TypedBufferSRV:        return GET_STATID(STAT_VulkanBindlessUniformTexelBufferDescriptorsAllocated);
	case ERHIDescriptorType::TypedBufferUAV:        return GET_STATID(STAT_VulkanBindlessStorageTexelBufferDescriptorsAllocated);
	case ERHIDescriptorType::BufferUAV:             return GET_STATID(STAT_VulkanBindlessStorageBufferDescriptorsAllocated);
	case ERHIDescriptorType::CBV:                   return GET_STATID(STAT_VulkanBindlessUniformBufferDescriptorsAllocated);
	case ERHIDescriptorType::BufferSRV:             return GET_STATID(STAT_VulkanBindlessUniformBufferDescriptorsAllocated);
	case ERHIDescriptorType::AccelerationStructure: return GET_STATID(STAT_VulkanBindlessAccelerationStructureDescriptorsAllocated);
	default: checkNoEntry();
	}

	return {};
}

static constexpr ERHIDescriptorTypeMask GetUEDescriptorTypeMaskFromVkDescriptorType(VkDescriptorType DescriptorType)
{
	switch (DescriptorType)
	{
	case VK_DESCRIPTOR_TYPE_SAMPLER:                    return ERHIDescriptorTypeMask::Sampler;
	case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:              return ERHIDescriptorTypeMask::TextureSRV;
	case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:              return ERHIDescriptorTypeMask::TextureUAV;
	case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:       return ERHIDescriptorTypeMask::TypedBufferSRV;
	case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:       return ERHIDescriptorTypeMask::TypedBufferUAV;
	case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:             return ERHIDescriptorTypeMask::BufferUAV;
	case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:             return ERHIDescriptorTypeMask::BufferSRV | ERHIDescriptorTypeMask::CBV;
	case VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR: return ERHIDescriptorTypeMask::AccelerationStructure;
	default: checkNoEntry();
	}

	return ERHIDescriptorTypeMask::None;
}

static constexpr VkDescriptorType GetVkDescriptorTypeFromUEDescriptorType(ERHIDescriptorType DescriptorType)
{
	switch (DescriptorType)
	{
	case ERHIDescriptorType::Sampler:               return VK_DESCRIPTOR_TYPE_SAMPLER;
	case ERHIDescriptorType::TextureSRV:            return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	case ERHIDescriptorType::TextureUAV:            return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
	case ERHIDescriptorType::TypedBufferSRV:        return VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
	case ERHIDescriptorType::TypedBufferUAV:        return VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;
	case ERHIDescriptorType::BufferUAV:             return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	case ERHIDescriptorType::BufferSRV:             return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	case ERHIDescriptorType::CBV:                   return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	case ERHIDescriptorType::AccelerationStructure: return VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
	default: checkNoEntry();
	}

	return VK_DESCRIPTOR_TYPE_MAX_ENUM;
}

static void CheckDescriptorHandleType(FRHIDescriptorHandle DescriptorHandle, ERHIDescriptorTypeMask ExpectedTypes)
{
	checkf(EnumHasAnyFlags(ExpectedTypes, DescriptorHandle.GetTypeMask()), TEXT("Unexpected descriptor type [%s], expected one of [%s]."),
		GetDescriptorTypeString(DescriptorHandle.GetType()), *GetDescriptorMaskString(ExpectedTypes));
}

extern TAutoConsoleVariable<int32> GCVarRobustBufferAccess;
static inline uint32 GetDescriptorTypeSize(FVulkanDevice& Device, VkDescriptorType DescriptorType)
{
	const bool bRobustBufferAccess = (GCVarRobustBufferAccess.GetValueOnAnyThread() > 0);
	const VkPhysicalDeviceDescriptorBufferPropertiesEXT& DescriptorBufferProperties = Device.GetOptionalExtensionProperties().DescriptorBufferProps;

	switch (DescriptorType)
	{
	case VK_DESCRIPTOR_TYPE_SAMPLER:
		return DescriptorBufferProperties.samplerDescriptorSize;
	case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
		return DescriptorBufferProperties.sampledImageDescriptorSize;
	case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
		return DescriptorBufferProperties.storageImageDescriptorSize;
	case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
		return bRobustBufferAccess ? DescriptorBufferProperties.robustUniformTexelBufferDescriptorSize
			: DescriptorBufferProperties.uniformTexelBufferDescriptorSize;
	case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
		return bRobustBufferAccess ? DescriptorBufferProperties.robustStorageTexelBufferDescriptorSize
			: DescriptorBufferProperties.storageTexelBufferDescriptorSize;
	case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
		return bRobustBufferAccess ? DescriptorBufferProperties.robustUniformBufferDescriptorSize
			: DescriptorBufferProperties.uniformBufferDescriptorSize;
	case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
		return bRobustBufferAccess ? DescriptorBufferProperties.robustStorageBufferDescriptorSize
			: DescriptorBufferProperties.storageBufferDescriptorSize;
	case VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR:
		return DescriptorBufferProperties.accelerationStructureDescriptorSize;
	case VK_DESCRIPTOR_TYPE_MUTABLE_EXT:
	{
		uint32 MutableDescriptorSize = FMath::Max3<uint32>(DescriptorBufferProperties.sampledImageDescriptorSize, DescriptorBufferProperties.storageImageDescriptorSize, DescriptorBufferProperties.accelerationStructureDescriptorSize);
		if (bRobustBufferAccess)
		{
			MutableDescriptorSize = FMath::Max3<uint32>(MutableDescriptorSize, DescriptorBufferProperties.robustUniformTexelBufferDescriptorSize, DescriptorBufferProperties.robustStorageTexelBufferDescriptorSize);
			MutableDescriptorSize = FMath::Max3<uint32>(MutableDescriptorSize, DescriptorBufferProperties.robustUniformBufferDescriptorSize, DescriptorBufferProperties.robustStorageBufferDescriptorSize);
		}
		else
		{
			MutableDescriptorSize = FMath::Max3<uint32>(MutableDescriptorSize, DescriptorBufferProperties.uniformTexelBufferDescriptorSize, DescriptorBufferProperties.storageTexelBufferDescriptorSize);
			MutableDescriptorSize = FMath::Max3<uint32>(MutableDescriptorSize, DescriptorBufferProperties.uniformBufferDescriptorSize, DescriptorBufferProperties.storageBufferDescriptorSize);
	}
		return MutableDescriptorSize;
}
	default: checkNoEntry();
	}
	return 0;
}


const VkPushConstantRange FVulkanBindlessDescriptorManager::PushConstantRanges[(uint8)FVulkanBindlessDescriptorManager::EPushConstantRangeType::Count] =
{
	// StaticUniformBuffers
	{
		.stageFlags = VK_SHADER_STAGE_ALL,
		.offset = 0,
		.size = (FRHIShaderBindingLayout::MaxUniformBufferEntries * sizeof(uint32))
	}

	// NOTE: Vulkan Core has a 128byte minimum (256 for Vulkan 1.4)
};


static inline VkMemoryPropertyFlags GetDescriptorBufferMemoryType(FVulkanDevice& Device)
{
	if (Device.SupportsDeviceLocalHostVisible())
	{
		return VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
	}

	return VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
}

inline FVulkanBindlessDescriptorManager::BindlessSetState& FVulkanBindlessDescriptorManager::GetBindlessState(ERHIDescriptorType RHIDescriptorType)
{
	check(RHIDescriptorType != ERHIDescriptorType::Invalid);
	return (RHIDescriptorType == ERHIDescriptorType::Sampler) ? SamplerState : ResourceState;
}

inline FVulkanBindlessDescriptorManager::BindlessSetState& FVulkanBindlessDescriptorManager::GetBindlessState(ERHIDescriptorTypeMask TypeMask)
{
	return EnumHasAnyFlags(TypeMask, ERHIDescriptorTypeMask::Sampler) ? SamplerState : ResourceState;
}

// Check all the requirements to be running in Bindless using Descriptor Heaps
static FVulkanBindlessDescriptorManager::EBindlessType VerifyDescriptorHeapSupport(FVulkanDevice& Device)
{
	const VkPhysicalDeviceProperties& GpuProps = Device.GetDeviceProperties();
	const FOptionalVulkanDeviceExtensions& OptionalDeviceExtensions = Device.GetOptionalExtensions();
	const VkPhysicalDeviceDescriptorHeapPropertiesEXT& DescriptorHeapProperties = Device.GetOptionalExtensionProperties().DescriptorHeapProps;

	const bool bMeetsExtensionsRequirements =
		OptionalDeviceExtensions.HasEXTDescriptorIndexing &&
		OptionalDeviceExtensions.HasBufferDeviceAddress &&
		OptionalDeviceExtensions.HasEXTDescriptorHeap &&
		OptionalDeviceExtensions.HasKHRMaintenance5;

	if (bMeetsExtensionsRequirements)
	{
		const uint32 ResourceDescriptorSize = FMath::Max(DescriptorHeapProperties.bufferDescriptorSize, DescriptorHeapProperties.imageDescriptorSize);
		const bool bMeetsPropertiesRequirements =
			// Our DXC does not yet support SamplerHeapEXT/ResourceHeapEXT builtins, 
			// so we bind the sampler and descriptor heaps as regular bindings in their own descriptor sets.
			// We still use an additional descriptor set for "single use" UBs, 
			// push constants with indices into the resource heap will be used to maintain compat with the push descriptors used by descriptor_buffers
			// (this might change if/when support for descriptor_buffers is dropped)
			(GpuProps.limits.maxBoundDescriptorSets >= 3) &&
			(DescriptorHeapProperties.maxResourceHeapSize >= GVulkanBindlessMaxResourceDescriptorCount * ResourceDescriptorSize + DescriptorHeapProperties.minResourceHeapReservedRange) &&
			(DescriptorHeapProperties.maxSamplerHeapSize >= GVulkanBindlessMaxSamplerDescriptorCount * DescriptorHeapProperties.samplerDescriptorSize + DescriptorHeapProperties.minSamplerHeapReservedRange) &&
			Device.GetDeviceMemoryManager().SupportsMemoryType(GetDescriptorBufferMemoryType(Device));

		if (bMeetsPropertiesRequirements)
		{
			UE_LOGF(LogRHI, Display, "Bindless will use VK_EXT_descriptor_heap extension.");
			return FVulkanBindlessDescriptorManager::EBindlessType::DescriptorHeap;
		}
		else
		{
			UE_LOGF(LogRHI, Display, "Bindless descriptor were requested but NOT enabled because of insufficient property support.");
		}
	}
	else
	{
		UE_LOGF(LogRHI, Display, "Bindless descriptor were requested but NOT enabled because of missing extension support.");
	}

	return FVulkanBindlessDescriptorManager::EBindlessType::Disabled;
}

// Check all the requirements to be running in Bindless using Descriptor Buffers
static FVulkanBindlessDescriptorManager::EBindlessType VerifyDescriptorBufferSupport(FVulkanDevice& Device)
{
	const VkPhysicalDeviceProperties& GpuProps = Device.GetDeviceProperties();
	const FOptionalVulkanDeviceExtensions& OptionalDeviceExtensions = Device.GetOptionalExtensions();
	const VkPhysicalDeviceDescriptorBufferPropertiesEXT& DescriptorBufferProperties = Device.GetOptionalExtensionProperties().DescriptorBufferProps;

	const bool bMeetsExtensionsRequirements =
		OptionalDeviceExtensions.HasEXTDescriptorIndexing &&
		OptionalDeviceExtensions.HasBufferDeviceAddress &&
		OptionalDeviceExtensions.HasEXTDescriptorBuffer &&
		OptionalDeviceExtensions.HasEXTMutableDescriptorType &&
		OptionalDeviceExtensions.HasKHRMaintenance5;

	if (bMeetsExtensionsRequirements)
	{
		// Requirements (lines up with descriptor sets and bindings from shader compilation):
		// - one descriptor set for sampler
		// - one descriptor set for resources
		// - one descriptor set for "single use" descriptor buffers
		// We bind one descriptor buffer for each descriptor set, so we need to support a minimum of 3 for each
		// When the implementation needs a buffer to back push descriptors, the one dedicated to them counts as a resource descriptor buffer
		const uint32 NumResourceDescriptorBuffers = (DescriptorBufferProperties.bufferlessPushDescriptors == VK_FALSE) ? 2 : 1;
		const bool bMeetsPropertiesRequirements =
			(GpuProps.limits.maxBoundDescriptorSets >= 3) &&
			(DescriptorBufferProperties.maxDescriptorBufferBindings >= 3) &&
			(DescriptorBufferProperties.maxResourceDescriptorBufferBindings >= NumResourceDescriptorBuffers) &&
			(DescriptorBufferProperties.maxSamplerDescriptorBufferBindings >= 1) &&
			Device.GetDeviceMemoryManager().SupportsMemoryType(GetDescriptorBufferMemoryType(Device));

		if (bMeetsPropertiesRequirements)
		{
			UE_LOGF(LogRHI, Display, "Bindless will use VK_EXT_descriptor_buffer extension.");
			return FVulkanBindlessDescriptorManager::EBindlessType::DescriptorBuffer;
		}
		else
		{
			UE_LOGF(LogRHI, Warning, "Bindless descriptor were requested but NOT enabled because of insufficient property support.");
		}
	}
	else
	{
		UE_LOGF(LogRHI, Warning, "Bindless descriptor were requested but NOT enabled because of missing extension support.");
	}

	return FVulkanBindlessDescriptorManager::EBindlessType::Disabled;
}

// Check all the requirements and select the descriptor extension to use (buffer vs heap)
static FVulkanBindlessDescriptorManager::EBindlessType VerifySupport(FVulkanDevice& Device, ERHIBindlessConfiguration BindlessConfig)
{
	FVulkanBindlessDescriptorManager::EBindlessType BindlessType = FVulkanBindlessDescriptorManager::EBindlessType::Disabled;

	if (BindlessConfig != ERHIBindlessConfiguration::Disabled)
	{
		if (BindlessConfig > ERHIBindlessConfiguration::RayTracing)
		{
			BindlessType = (GVulkanBindlessPreferredExtension == 0) ? VerifyDescriptorBufferSupport(Device) : VerifyDescriptorHeapSupport(Device);

			if (BindlessType == FVulkanBindlessDescriptorManager::EBindlessType::Disabled)
			{
				BindlessType = (GVulkanBindlessPreferredExtension == 0) ? VerifyDescriptorHeapSupport(Device) : VerifyDescriptorBufferSupport(Device);
			}
		}
		else
		{
			UE_LOGF(LogRHI, Warning, "Bindless in Vulkan must currently be fully enabled (all samplers and resources) or fully disabled.");
		}
	}

	if (BindlessType != FVulkanBindlessDescriptorManager::EBindlessType::Disabled)
	{
		extern TAutoConsoleVariable<int32> GDynamicGlobalUBs;
		if (GDynamicGlobalUBs->GetInt() != 0)
		{
			UE_LOGF(LogRHI, Warning, "Dynamic Uniform Buffers are enabled, but they will not be used with Vulkan bindless.");
		}
	}

	return BindlessType;
}


FVulkanBindlessDescriptorManager::FVulkanBindlessDescriptorManager(FVulkanDevice& InDevice)
	: Device(InDevice)
{
	for (FPipe& Pipe : Pipes)
	{
		FMemory::Memzero(Pipe.BufferBindingInfo);
	}
	for (uint32 Index = 0; Index < VulkanBindless::MaxNumSets; Index++)
	{
		BufferIndices[Index] = Index;
	}

	Configuration = UE::RHICore::GetBindlessConfigurationOnStartup(GMaxRHIShaderPlatform);

	BindlessType = VerifySupport(Device, Configuration);

	if (BindlessType == EBindlessType::Disabled)
	{
		UE_LOGF(LogVulkanRHI, Display, "Configuration requested bindless, but it is not supported.");
		Configuration = ERHIBindlessConfiguration::Disabled;
	}
}

FVulkanBindlessDescriptorManager::~FVulkanBindlessDescriptorManager()
{
	checkf(BindlessPipelineLayout == VK_NULL_HANDLE, TEXT("DeInit() was not called on FVulkanBindlessDescriptorManager!"));
}

bool FVulkanBindlessDescriptorManager::SupportsBindlessAccelerationStructures() const
{
	if (!IsSupported() || !Device.GetOptionalExtensions().HasRaytracingExtensions())
	{
		return false;
	}

	// Descriptor heaps are always supported
	if (UseDescriptorHeaps())
	{
		return true;
	}

	// Need to check against mutable descriptors for descriptor buffers
	const VkDescriptorType DescriptorTypes[] = {
		VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
		VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
		VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
		VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER,
		VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
		VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
		VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR
	};

	const VkMutableDescriptorTypeListEXT MutableDescriptorTypeList = {
		.descriptorTypeCount = UE_ARRAY_COUNT(DescriptorTypes),
		.pDescriptorTypes = DescriptorTypes
	};

	const VkMutableDescriptorTypeCreateInfoEXT MutableDescriptorTypeCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT,
		.pNext = nullptr,
		.mutableDescriptorTypeListCount = 1,
		.pMutableDescriptorTypeLists = &MutableDescriptorTypeList
	};

	const VkDescriptorSetLayoutBinding DescriptorSetLayoutBinding = {
		.binding = 0,
		.descriptorType = VK_DESCRIPTOR_TYPE_MUTABLE_EXT,
		.descriptorCount = 1,
		.stageFlags = VK_SHADER_STAGE_ALL,
		.pImmutableSamplers = nullptr
	};

	const VkDescriptorSetLayoutCreateInfo DescriptorSetLayoutCreateInfo = {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
		.pNext = &MutableDescriptorTypeCreateInfo,
		.flags = 0,
		.bindingCount = 1,
		.pBindings = &DescriptorSetLayoutBinding
	};

	VkDescriptorSetLayoutSupport LayoutSupport = {
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT,
		.pNext = nullptr,
		.supported = false
	};
	VulkanRHI::vkGetDescriptorSetLayoutSupport(Device.GetHandle(), &DescriptorSetLayoutCreateInfo, &LayoutSupport);

	return (LayoutSupport.supported == VK_TRUE);
}

void FVulkanBindlessDescriptorManager::Init()
{
	ConfiguredPipelines = ERHIPipeline::Graphics | (Device.HasAsyncComputeQueue() ? ERHIPipeline::AsyncCompute : ERHIPipeline::None);

	switch (BindlessType)
	{
	case FVulkanBindlessDescriptorManager::EBindlessType::DescriptorHeap:
		InitDescriptorHeaps();
		break;
	case FVulkanBindlessDescriptorManager::EBindlessType::DescriptorBuffer:
		InitDescriptorBuffers();
		break;
	case FVulkanBindlessDescriptorManager::EBindlessType::Disabled:
		// Do nothing;
		break;
	}
}

void FVulkanBindlessDescriptorManager::AllocateDescriptorMemory(FDescriptorMemory& OutMemory, uint32 Size, VkBufferUsageFlags BufferUsageFlags)
{
	const VkDevice DeviceHandle = Device.GetHandle();

	OutMemory.BufferHandle = Device.CreateBuffer(Size, BufferUsageFlags);

	VkMemoryRequirements BufferMemoryReqs;
	FMemory::Memzero(BufferMemoryReqs);
	VulkanRHI::vkGetBufferMemoryRequirements(DeviceHandle, OutMemory.BufferHandle, &BufferMemoryReqs);
	check(BufferMemoryReqs.size >= Size);

	uint32 MemoryTypeIndex = 0;
	VERIFYVULKANRESULT(Device.GetDeviceMemoryManager().GetMemoryTypeFromProperties(BufferMemoryReqs.memoryTypeBits, GetDescriptorBufferMemoryType(Device), &MemoryTypeIndex));

	const VkMemoryAllocateFlagsInfo FlagsInfo = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
		.pNext = nullptr,
		.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
		.deviceMask = 0
	};

	const VkMemoryAllocateInfo AllocateInfo = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.pNext = &FlagsInfo,
		.allocationSize = BufferMemoryReqs.size,
		.memoryTypeIndex = MemoryTypeIndex
	};

	VERIFYVULKANRESULT(VulkanRHI::vkAllocateMemory(DeviceHandle, &AllocateInfo, VULKAN_CPU_ALLOCATOR, &OutMemory.MemoryHandle));
	VERIFYVULKANRESULT(VulkanRHI::vkBindBufferMemory(DeviceHandle, OutMemory.BufferHandle, OutMemory.MemoryHandle, 0));
	VERIFYVULKANRESULT(VulkanRHI::vkMapMemory(DeviceHandle, OutMemory.MemoryHandle, 0, VK_WHOLE_SIZE, 0, (void**)&OutMemory.MappedPointer));
	FMemory::Memzero(OutMemory.MappedPointer, AllocateInfo.allocationSize);

	const VkBufferDeviceAddressInfo AddressInfo = {
		.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
		.pNext = nullptr,
		.buffer = OutMemory.BufferHandle
	};
	OutMemory.Address = VulkanRHI::vkGetBufferDeviceAddressKHR(DeviceHandle, &AddressInfo);
}

void FVulkanBindlessDescriptorManager::AllocatePipeMemory(BindlessSetState& InOutState, uint32 Size, VkBufferUsageFlags BufferUsageFlags)
{
	for (ERHIPipeline Pipeline : MakeFlagsRange(ConfiguredPipelines))
	{
		AllocateDescriptorMemory(GetPipeMemory(Pipeline, InOutState), Size, BufferUsageFlags);
	}
}

void FVulkanBindlessDescriptorManager::InitDescriptorHeaps()
{
	const VkPhysicalDeviceDescriptorHeapPropertiesEXT& DescriptorHeapProperties = Device.GetOptionalExtensionProperties().DescriptorHeapProps;
	const bool bHasRaytracingExtensions = Device.GetOptionalExtensions().HasRaytracingExtensions();

	auto CreateDescriptorHeap = [this](uint32 HeapSize, uint32 ReservedSize, BindlessSetState& InOutState, VkBindHeapInfoEXT FPipe::* BindHeapInfo)
	{
		const VkBufferUsageFlags BufferUsageFlags = VK_BUFFER_USAGE_DESCRIPTOR_HEAP_BIT_EXT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
		AllocatePipeMemory(InOutState, HeapSize, BufferUsageFlags);

		for (ERHIPipeline Pipeline : MakeFlagsRange(ConfiguredPipelines))
		{
			Pipes[Pipeline].*BindHeapInfo =
			{
				.sType = VK_STRUCTURE_TYPE_BIND_HEAP_INFO_EXT,
				.pNext = nullptr,
				.heapRange = {
					.address = GetPipeMemory(Pipeline, InOutState).Address,
					.size = HeapSize,
				},
				.reservedRangeOffset = HeapSize - ReservedSize,
				.reservedRangeSize = ReservedSize,
			};
		}
	};

	// Create the sampler heap
	{
		SamplerState.DescriptorSize = DescriptorHeapProperties.samplerDescriptorSize;

		const uint32 SamplerHeapSize = GVulkanBindlessMaxSamplerDescriptorCount * SamplerState.DescriptorSize + DescriptorHeapProperties.minSamplerHeapReservedRange;
		CreateDescriptorHeap(SamplerHeapSize, DescriptorHeapProperties.minSamplerHeapReservedRange, SamplerState, &FPipe::SamplerBindHeapInfo);

		TArray<TStatId, TInlineAllocator<1>> AllocatorStats;
		AllocatorStats.Emplace(GET_STATID(STAT_BindlessSamplerDescriptorsAllocated));
		SamplerState.Allocator = new FRHIHeapDescriptorAllocator(ERHIDescriptorTypeMask::Sampler, GVulkanBindlessMaxSamplerDescriptorCount, TConstArrayView<TStatId>(AllocatorStats));
	}
	
	// Create the resource heap
	{
		ResourceState.DescriptorSize = FMath::Max(DescriptorHeapProperties.bufferDescriptorSize, DescriptorHeapProperties.imageDescriptorSize);

		const uint32 ResourceHeapSize = GVulkanBindlessMaxResourceDescriptorCount * ResourceState.DescriptorSize + DescriptorHeapProperties.minResourceHeapReservedRange;
		CreateDescriptorHeap(ResourceHeapSize, DescriptorHeapProperties.minResourceHeapReservedRange, ResourceState, &FPipe::ResourceBindHeapInfo);

		TArray<TStatId, TInlineAllocator<1>> AllocatorStats;
		AllocatorStats.Emplace(GET_STATID(STAT_BindlessResourceDescriptorsAllocated));
		ERHIDescriptorTypeMask TypeMask{};
		EnumAddFlags(TypeMask, ERHIDescriptorTypeMask::TextureSRV);
		EnumAddFlags(TypeMask, ERHIDescriptorTypeMask::TextureUAV);
		EnumAddFlags(TypeMask, ERHIDescriptorTypeMask::TypedBufferSRV);
		EnumAddFlags(TypeMask, ERHIDescriptorTypeMask::TypedBufferUAV);
		EnumAddFlags(TypeMask, ERHIDescriptorTypeMask::BufferUAV); // VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
		EnumAddFlags(TypeMask, ERHIDescriptorTypeMask::BufferSRV | ERHIDescriptorTypeMask::CBV); // VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
		if (bHasRaytracingExtensions)
		{
			EnumAddFlags(TypeMask, ERHIDescriptorTypeMask::AccelerationStructure); // VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR
		}

		ResourceState.Allocator = new FRHIHeapDescriptorAllocator(TypeMask, GVulkanBindlessMaxResourceDescriptorCount, TConstArrayView<TStatId>(AllocatorStats));
	}

	GRHIGlobals.DescriptorTypeGroups.Emplace(SamplerState.Allocator->GetTypeMask());
	GRHIGlobals.DescriptorTypeGroups.Emplace(ResourceState.Allocator->GetTypeMask());

	// Create the binding mappings
	{
		HeapOnlyBindingMappings.SetNum(2);
		VkDescriptorSetAndBindingMappingEXT& SamplerHeapMapping = HeapOnlyBindingMappings[VulkanBindless::BindlessSamplerSet];
		VkDescriptorSetAndBindingMappingEXT& ResourceHeapMapping = HeapOnlyBindingMappings[VulkanBindless::BindlessResourceSet];

		// Setup a common mapping for our sampler and resources heaps (will be inserted in all arrays)
		SamplerHeapMapping = {
			.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_AND_BINDING_MAPPING_EXT,
			.pNext = nullptr,
			.descriptorSet = VulkanBindless::BindlessSamplerSet,
			.firstBinding = 0,
			.bindingCount = 1,
			.resourceMask = VK_SPIRV_RESOURCE_TYPE_SAMPLER_BIT_EXT,
			.source = VK_DESCRIPTOR_MAPPING_SOURCE_HEAP_WITH_CONSTANT_OFFSET_EXT,
			.sourceData = {
				.constantOffset = {
					.heapOffset = 0,
					.heapArrayStride = SamplerState.DescriptorSize,
					.pEmbeddedSampler = nullptr,
					.samplerHeapOffset = 0,
					.samplerHeapArrayStride = 0 // only used for combined image sampler
				}
			}
		};

		const VkSpirvResourceTypeFlagsEXT SpirvResourceTypeFlags = VK_SPIRV_RESOURCE_TYPE_SAMPLED_IMAGE_BIT_EXT | VK_SPIRV_RESOURCE_TYPE_READ_ONLY_IMAGE_BIT_EXT | VK_SPIRV_RESOURCE_TYPE_READ_WRITE_IMAGE_BIT_EXT |
			VK_SPIRV_RESOURCE_TYPE_UNIFORM_BUFFER_BIT_EXT | VK_SPIRV_RESOURCE_TYPE_READ_ONLY_STORAGE_BUFFER_BIT_EXT | VK_SPIRV_RESOURCE_TYPE_READ_WRITE_STORAGE_BUFFER_BIT_EXT |
			(bHasRaytracingExtensions ? VK_SPIRV_RESOURCE_TYPE_ACCELERATION_STRUCTURE_BIT_EXT : 0);

		ResourceHeapMapping = {
			.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_AND_BINDING_MAPPING_EXT,
			.pNext = nullptr,
			.descriptorSet = VulkanBindless::BindlessResourceSet,
			.firstBinding = 0,
			.bindingCount = 1,
			.resourceMask = SpirvResourceTypeFlags,
			.source = VK_DESCRIPTOR_MAPPING_SOURCE_HEAP_WITH_CONSTANT_OFFSET_EXT,
			.sourceData = {
				.constantOffset = {
					.heapOffset = 0,
					.heapArrayStride = ResourceState.DescriptorSize,
					.pEmbeddedSampler = nullptr,
					.samplerHeapOffset = 0,
					.samplerHeapArrayStride = 0
				}
			}
		};


		for (int32 StageIndex = 0; StageIndex < SF_NumGraphicsFrequencies; ++StageIndex)
		{
			const EShaderFrequency Frequency = (EShaderFrequency)StageIndex;
			check(IsValidGraphicsFrequency(Frequency));

			// Work around the limits imposed by shared support with descriptor_buffer and push_descriptors
			const int32 PushDescriptorOffset = VulkanBindless::GetOffsetForFrequency(Frequency);
			TArray<VkDescriptorSetAndBindingMappingEXT>& StageBindingMappings = GraphicsBindingMappings[StageIndex];

			// Until our DXC supports SamplerHeapEXT / ResourceHeapEXT builtins, add bindings for sampler and resource heaps
			StageBindingMappings.SetNum(VulkanBindless::MaxUniformBuffersPerStage + 2);
			StageBindingMappings[VulkanBindless::MaxUniformBuffersPerStage + 0] = SamplerHeapMapping;
			StageBindingMappings[VulkanBindless::MaxUniformBuffersPerStage + 1] = ResourceHeapMapping;

			for (uint32 UBIndex = 0; UBIndex < (uint32)VulkanBindless::MaxUniformBuffersPerStage; ++UBIndex)
			{
				const uint32 ShaderBindingIndex = (PushDescriptorOffset < 0) ? (VulkanBindless::MaxUniformBuffersTotal - UBIndex - 1) : (PushDescriptorOffset + UBIndex);

				StageBindingMappings[UBIndex] = {
					.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_AND_BINDING_MAPPING_EXT,
					.pNext = nullptr,
					.descriptorSet = VulkanBindless::BindlessSingleUseUniformBufferSet,
					.firstBinding = ShaderBindingIndex,
					.bindingCount = 1,
					.resourceMask = VK_SPIRV_RESOURCE_TYPE_UNIFORM_BUFFER_BIT_EXT,
					.source = VK_DESCRIPTOR_MAPPING_SOURCE_HEAP_WITH_PUSH_INDEX_EXT,
					.sourceData = {
						.pushIndex = {
							.heapOffset = 0,
							.pushOffset = GetBindingPushDataOffset(Frequency, UBIndex),
							.heapIndexStride = ResourceState.DescriptorSize,
							.heapArrayStride = ResourceState.DescriptorSize,
							.pEmbeddedSampler = nullptr,
							.useCombinedImageSamplerIndex = false,
							.samplerHeapOffset = 0,
							.samplerPushOffset = 0,
							.samplerHeapIndexStride = 0,
							.samplerHeapArrayStride = 0
						}
					}
				};
			}

			// Create another version of the mappings with a push address in slot 0
			GraphicsBindingMappingsWithPushAddr[StageIndex] = GraphicsBindingMappings[StageIndex];
			GraphicsBindingMappingsWithPushAddr[StageIndex][0].source = VK_DESCRIPTOR_MAPPING_SOURCE_PUSH_ADDRESS_EXT;
			GraphicsBindingMappingsWithPushAddr[StageIndex][0].sourceData.pushAddressOffset = GetBindingPushDataOffset(Frequency, 0);
			checkf(GraphicsBindingMappingsWithPushAddr[StageIndex][0].sourceData.pushAddressOffset % 8 == 0, TEXT("DESCRIPTOR_MAPPING_SOURCE_PUSH_ADDRESS requires 8byte alignment"));
		}

		// Until our DXC supports SamplerHeapEXT / ResourceHeapEXT builtins, add bindings for sampler and resource heaps
		ComputeBindingMappings.SetNum(VulkanBindless::MaxUniformBuffersPerStage + 2);
		ComputeBindingMappings[VulkanBindless::MaxUniformBuffersPerStage + 0] = SamplerHeapMapping;
		ComputeBindingMappings[VulkanBindless::MaxUniformBuffersPerStage + 1] = ResourceHeapMapping;
		for (uint32 UBIndex = 0; UBIndex < (uint32)VulkanBindless::MaxUniformBuffersPerStage; ++UBIndex)
		{
			ComputeBindingMappings[UBIndex] = {
				.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_AND_BINDING_MAPPING_EXT,
				.pNext = nullptr,
				.descriptorSet = VulkanBindless::BindlessSingleUseUniformBufferSet,
				.firstBinding = UBIndex,
				.bindingCount = 1,
				.resourceMask = VK_SPIRV_RESOURCE_TYPE_UNIFORM_BUFFER_BIT_EXT,
				.source = VK_DESCRIPTOR_MAPPING_SOURCE_HEAP_WITH_PUSH_INDEX_EXT,
				.sourceData = {
					.pushIndex = {
						.heapOffset = 0,
						.pushOffset = GetBindingPushDataOffset(SF_Compute, UBIndex),
						.heapIndexStride = ResourceState.DescriptorSize,
						.heapArrayStride = ResourceState.DescriptorSize,
						.pEmbeddedSampler = nullptr,
						.useCombinedImageSamplerIndex = false,
						.samplerHeapOffset = 0,
						.samplerPushOffset = 0,
						.samplerHeapIndexStride = 0,
						.samplerHeapArrayStride = 0
					}
				}
			};
		}

		// Create another version of the mappings with a push address in slot 0
		ComputeBindingMappingsWithPushAddr = ComputeBindingMappings;
		ComputeBindingMappingsWithPushAddr[0].source = VK_DESCRIPTOR_MAPPING_SOURCE_PUSH_ADDRESS_EXT;
		ComputeBindingMappingsWithPushAddr[0].sourceData.pushAddressOffset = GetBindingPushDataOffset(SF_Compute, 0);
		checkf(ComputeBindingMappingsWithPushAddr[0].sourceData.pushAddressOffset % 8 == 0, TEXT("DESCRIPTOR_MAPPING_SOURCE_PUSH_ADDRESS requires 8byte alignment"));
	}
}

uint32 FVulkanBindlessDescriptorManager::GetBindingPushDataOffset(EShaderFrequency Frequency, uint32 BindingIndex)
{
	// Use by descriptor heaps (not bound by the limits of push descriptors)

	// Bindings are placed in push data after the static uniform buffers
	constexpr uint32 PushConstantOffset = (FRHIShaderBindingLayout::MaxUniformBufferEntries * sizeof(uint32));
	static_assert(PushConstantOffset % 8 == 0, "Spec requires push addresses offsets to be 8byte aligned");

	// A full stage has MaxUniformBuffersPerStage indices.  
	// The first one is 64bit in case an address is used directly (in the case of temporary buffers for globals)
	// The other bindings all use 32bit indices into the resource heap
	// Spec requires push addresses offsets to be 8byte aligned, so make sure the first item of each stage respects this
	constexpr uint32 FullStageSize = Align(sizeof(uint64) + ((VulkanBindless::MaxUniformBuffersPerStage - 1) * sizeof(uint32)), 8u);
	const uint32 BindingOffset = (BindingIndex == 0) ? 0u : 4u + (BindingIndex * sizeof(uint32));

	static_assert(PushConstantOffset + 3 * FullStageSize <= 256, "Push data exceeds the 256bytes guarantee of Vulkan 1.4.");

	switch (Frequency)
	{
	case SF_Vertex:			return PushConstantOffset + BindingOffset;
	case SF_Mesh:			return PushConstantOffset + BindingOffset;

	case SF_Pixel:			return PushConstantOffset + FullStageSize + BindingOffset;

	case SF_Geometry:		return PushConstantOffset + (2 * FullStageSize) + BindingOffset;
	case SF_Amplification:	return PushConstantOffset + (2 * FullStageSize) + BindingOffset;

	case SF_Compute:		return PushConstantOffset + BindingOffset;

	case SF_RayGen:
	case SF_RayMiss:
	case SF_RayHitGroup:
	case SF_RayCallable:	return PushConstantOffset + BindingOffset;
	default:
		checkf(false, TEXT("Invalid shader frequency %d"), (int32)Frequency);
		break;
	}

	return 0;
}

void FVulkanBindlessDescriptorManager::GetDescriptorSetLayoutCreateInfo(FDescriptorBufferDescriptorSetInfos& OutInfo)
{
	check(UseDescriptorBuffers());

	// Common to all
	OutInfo.DescriptorBindingFlags = 0; // NOTE: Eventually change to VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT
	OutInfo.DescriptorSetLayoutBindingFlagsCreateInfo =
	{
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
		.pNext = nullptr,
		.bindingCount = 1,
		.pBindingFlags = &OutInfo.DescriptorBindingFlags
	};

	// Fill VulkanBindless::EDescriptorSets::BindlessSamplerSet
	{
		OutInfo.SamplerDescriptorSetLayoutBindings =
		{
			.binding = 0,
			.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
			.descriptorCount = (uint32)GVulkanBindlessMaxSamplerDescriptorCount,
			.stageFlags = VK_SHADER_STAGE_ALL,
			.pImmutableSamplers = nullptr
		};

		// NOTE: Eventually add VkDescriptorSetLayoutBindingFlagsCreateInfo to pNext for VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT
		OutInfo.DescriptorSetLayoutCreateInfo[VulkanBindless::EDescriptorSets::BindlessSamplerSet] =
		{
			.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
			.pNext = (void*)&OutInfo.DescriptorSetLayoutBindingFlagsCreateInfo,
			.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT,
			.bindingCount = 1,
			.pBindings = &OutInfo.SamplerDescriptorSetLayoutBindings
		};
	}

	// Fill VulkanBindless::EDescriptorSets::BindlessResourceSet
	{
		OutInfo.ResourceDescriptorSetLayoutBindings =
		{
			.binding = 0,
			.descriptorType = VK_DESCRIPTOR_TYPE_MUTABLE_EXT,
			.descriptorCount = (uint32)GVulkanBindlessMaxResourceDescriptorCount,
			.stageFlags = VK_SHADER_STAGE_ALL,
			.pImmutableSamplers = nullptr
		};

		const uint32 MutableTypeCount = ResourceState.DescriptorTypes.Num() - 1;
		OutInfo.MutableDescriptorTypeList =
		{
			.descriptorTypeCount = MutableTypeCount,
			.pDescriptorTypes = ResourceState.DescriptorTypes.GetData()
		};

		OutInfo.MutableDescriptorTypeCreateInfo =
		{
			.sType = VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT,
			.pNext = &OutInfo.DescriptorSetLayoutBindingFlagsCreateInfo,
			.mutableDescriptorTypeListCount = 1,
			.pMutableDescriptorTypeLists = &OutInfo.MutableDescriptorTypeList
		};

		// NOTE: Eventually add VkDescriptorSetLayoutBindingFlagsCreateInfo to pNext for VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT
		OutInfo.DescriptorSetLayoutCreateInfo[VulkanBindless::EDescriptorSets::BindlessResourceSet] =
		{
			.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
			.pNext = (void*)&OutInfo.MutableDescriptorTypeCreateInfo,
			.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT,
			.bindingCount = 1,
			.pBindings = &OutInfo.ResourceDescriptorSetLayoutBindings
		};
	}

	// Fill VulkanBindless::EDescriptorSets::BindlessSingleUseUniformBufferSet
	{
		for (uint32 BindingIndex = 0; BindingIndex < UE_ARRAY_COUNT(OutInfo.UBDescriptorSetLayoutBindings); ++BindingIndex)
		{
			OutInfo.UBDescriptorSetLayoutBindings[BindingIndex] =
			{
				.binding = BindingIndex,
				.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
				.descriptorCount = 1,
				.stageFlags = VK_SHADER_STAGE_ALL,
				.pImmutableSamplers = nullptr
			};
		}

		OutInfo.DescriptorSetLayoutCreateInfo[VulkanBindless::EDescriptorSets::BindlessSingleUseUniformBufferSet] =
		{
			.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
			.pNext = nullptr,
			.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
			.bindingCount = UE_ARRAY_COUNT(OutInfo.UBDescriptorSetLayoutBindings),
			.pBindings = OutInfo.UBDescriptorSetLayoutBindings
		};
	}
}

void FVulkanBindlessDescriptorManager::InitDescriptorBuffers()
{
	const VkDevice DeviceHandle = Device.GetHandle();
	const VkPhysicalDeviceDescriptorBufferPropertiesEXT& DescriptorBufferProperties = Device.GetOptionalExtensionProperties().DescriptorBufferProps;

	const VkBufferUsageFlags BufferUsageFlags = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT;

	{
		// Split up the descriptor types handled by each state
		// 0 - Samplers
		// 1 - All resources types (using mutable)
		{
			SamplerState.DescriptorTypes.Add(VK_DESCRIPTOR_TYPE_SAMPLER);

			ResourceState.DescriptorTypes.Add(VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
			ResourceState.DescriptorTypes.Add(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
			ResourceState.DescriptorTypes.Add(VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER);
			ResourceState.DescriptorTypes.Add(VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER);
			ResourceState.DescriptorTypes.Add(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
			ResourceState.DescriptorTypes.Add(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
			if (Device.GetOptionalExtensions().HasRaytracingExtensions() && SupportsBindlessAccelerationStructures())
			{
				ResourceState.DescriptorTypes.Add(VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR);
			}

			// Add at the end so it can be excluded using Num-1 when only actual types are desired
			ResourceState.DescriptorTypes.Add(VK_DESCRIPTOR_TYPE_MUTABLE_EXT);
		}

		// Setup the sampler states
		{
			SamplerState.DescriptorSize = GetDescriptorTypeSize(Device, VK_DESCRIPTOR_TYPE_SAMPLER);
			checkf((SamplerState.DescriptorSize > 0), TEXT("Descriptor Type [VK_DESCRIPTOR_TYPE_SAMPLER] returned an invalid descriptor size!"));
			SamplerState.DescriptorCapacity = GVulkanBindlessMaxSamplerDescriptorCount;
			checkf((SamplerState.DescriptorCapacity > 0), TEXT("Descriptor Type [VK_DESCRIPTOR_TYPE_SAMPLER] returned an invalid descriptor count!"));

			const ERHIDescriptorTypeMask TypeMask = RHIDescriptorTypeMaskFromType(ERHIDescriptorType::Sampler);
			TArray<TStatId, TInlineAllocator<1>> AllocatorStats;
			AllocatorStats.Emplace(GET_STATID(STAT_BindlessSamplerDescriptorsAllocated));
			SamplerState.Allocator = new FRHIHeapDescriptorAllocator(TypeMask, SamplerState.DescriptorCapacity, TConstArrayView<TStatId>(AllocatorStats));
		}

		// Setup the mutable resource descriptor states
		{
			ResourceState.DescriptorSize = GetDescriptorTypeSize(Device, VK_DESCRIPTOR_TYPE_MUTABLE_EXT);
			checkf((ResourceState.DescriptorSize > 0), TEXT("Descriptor Type [VK_DESCRIPTOR_TYPE_MUTABLE_EXT] returned an invalid descriptor size!"));
			ResourceState.DescriptorCapacity = GVulkanBindlessMaxResourceDescriptorCount;
			checkf((ResourceState.DescriptorCapacity > 0), TEXT("Descriptor Type [VK_DESCRIPTOR_TYPE_MUTABLE_EXT] returned an invalid descriptor count!"));

			ERHIDescriptorTypeMask TypeMask{};
			TArray<TStatId, TInlineAllocator<1>> AllocatorStats;
			AllocatorStats.Emplace(GET_STATID(STAT_BindlessResourceDescriptorsAllocated));
			for (int32 TypeIndex = 0; TypeIndex < ResourceState.DescriptorTypes.Num() - 1; ++TypeIndex)
			{
				const VkDescriptorType DescriptorType = ResourceState.DescriptorTypes[TypeIndex];
				EnumAddFlags(TypeMask, GetUEDescriptorTypeMaskFromVkDescriptorType(DescriptorType));
			}
			ResourceState.Allocator = new FRHIHeapDescriptorAllocator(TypeMask, ResourceState.DescriptorCapacity, TConstArrayView<TStatId>(AllocatorStats));
		}


		// Fill the DescriptorSetLayout for a BindlessSetState
		auto CreateDescriptorSetLayout = [&DeviceHandle](const VkDescriptorSetLayoutCreateInfo& DescriptorSetLayoutCreateInfo)
		{
			VkDescriptorSetLayout DescriptorSetLayout = VK_NULL_HANDLE;
			VERIFYVULKANRESULT(VulkanRHI::vkCreateDescriptorSetLayout(DeviceHandle, &DescriptorSetLayoutCreateInfo, VULKAN_CPU_ALLOCATOR, &DescriptorSetLayout));

			// Safe check
			if (!VKHasAnyFlags(DescriptorSetLayoutCreateInfo.flags, VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR))
			{
				VkDeviceSize BindingOffset = 0;
				VulkanRHI::vkGetDescriptorSetLayoutBindingOffsetEXT(DeviceHandle, DescriptorSetLayout, 0u, &BindingOffset);
				check(BindingOffset == 0);
			}

			return DescriptorSetLayout;
		};


		// Create the descriptor buffer for a BindlessSetState
		auto CreateDescriptorBuffer = [&](BindlessSetState& InOutState, uint32 SetIndex)
		{
			const bool IsSamplerSet = (InOutState.DescriptorTypes[0] == VK_DESCRIPTOR_TYPE_SAMPLER);
			const VkBufferUsageFlags BufferUsageFlags =
				VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
				VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
				VK_BUFFER_USAGE_TRANSFER_DST_BIT |
				(IsSamplerSet ? VK_BUFFER_USAGE_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT : VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT);

			const uint32 DescriptorBufferSize = InOutState.DescriptorSize * InOutState.DescriptorCapacity;
			InOutState.CPUDescriptorMemory = reinterpret_cast<uint8*>(FMemory::MallocZeroed(DescriptorBufferSize));

			VkDeviceSize LayoutSizeInBytes = 0;
			VulkanRHI::vkGetDescriptorSetLayoutSizeEXT(DeviceHandle, InOutState.DescriptorSetLayout, &LayoutSizeInBytes);
			// Double check that the layout follows the rules for a single binding with an array of descriptors that are tightly packed
			if (LayoutSizeInBytes == 0)
			{
				// Reported this way by older drivers, log it as a warning.
				UE_LOGF(LogRHI, Warning, "vkGetDescriptorSetLayoutSizeEXT returned 0! Expected size: %u.", DescriptorBufferSize);
			}
			else
			{
				checkf((LayoutSizeInBytes == DescriptorBufferSize),
					TEXT("vkGetDescriptorSetLayoutSizeEXT returned %u instead of expected size of %u."),
					(uint32)LayoutSizeInBytes, DescriptorBufferSize);
			}

			if (IsSamplerSet)
			{
				checkf(DescriptorBufferSize < DescriptorBufferProperties.samplerDescriptorBufferAddressSpaceSize,
					TEXT("Sampler descriptor buffer size [%u] exceeded maximum [%llu]."),
					DescriptorBufferSize, DescriptorBufferProperties.samplerDescriptorBufferAddressSpaceSize);
			}
			else
			{
				checkf(DescriptorBufferSize < DescriptorBufferProperties.resourceDescriptorBufferAddressSpaceSize,
					TEXT("Combined resource descriptor buffer size of [%u] exceeded maximum [%llu]."),
					DescriptorBufferSize, DescriptorBufferProperties.resourceDescriptorBufferAddressSpaceSize);
			}

			AllocatePipeMemory(InOutState, DescriptorBufferSize, BufferUsageFlags);

			for (ERHIPipeline Pipeline : MakeFlagsRange(ConfiguredPipelines))
			{
				VkDescriptorBufferBindingInfoEXT& BindingInfo = Pipes[Pipeline].BufferBindingInfo[SetIndex];
				ZeroVulkanStruct(BindingInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_BUFFER_BINDING_INFO_EXT);
				BindingInfo.address = GetPipeMemory(Pipeline, InOutState).Address;
				BindingInfo.usage = BufferUsageFlags;
			}

			// Add the types to the global groups
			GRHIGlobals.DescriptorTypeGroups.Emplace(InOutState.Allocator->GetTypeMask());
		};

		// Create the descriptor set layouts
		{
			FDescriptorBufferDescriptorSetInfos Infos;
			GetDescriptorSetLayoutCreateInfo(Infos);

			SamplerState.DescriptorSetLayout = CreateDescriptorSetLayout(Infos.DescriptorSetLayoutCreateInfo[VulkanBindless::EDescriptorSets::BindlessSamplerSet]);
			VULKAN_SET_DEBUG_NAME(Device, VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, SamplerState.DescriptorSetLayout, TEXT("BindlessDescriptorSet(%s)"), TEXT("Sampler"));
			CreateDescriptorBuffer(SamplerState, VulkanBindless::BindlessSamplerSet);

			ResourceState.DescriptorSetLayout = CreateDescriptorSetLayout(Infos.DescriptorSetLayoutCreateInfo[VulkanBindless::EDescriptorSets::BindlessResourceSet]);
			VULKAN_SET_DEBUG_NAME(Device, VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, ResourceState.DescriptorSetLayout, TEXT("BindlessDescriptorSet(%s)"), TEXT("Resources"));
			CreateDescriptorBuffer(ResourceState, VulkanBindless::BindlessResourceSet);

			checkSlow(SingleUseUBDescriptorSetLayout == VK_NULL_HANDLE);
			SingleUseUBDescriptorSetLayout = CreateDescriptorSetLayout(Infos.DescriptorSetLayoutCreateInfo[VulkanBindless::EDescriptorSets::BindlessSingleUseUniformBufferSet]);
			VULKAN_SET_DEBUG_NAME(Device, VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, SingleUseUBDescriptorSetLayout, TEXT("UBPushDescriptors(%d)"), VulkanBindless::MaxUniformBuffersTotal);
		}

		// Without bufferless push descriptors, the implementation needs a bound descriptor buffer with the push usage to back the uniform buffers pushed by RegisterUniformBuffers().
		// How the implementation uses that buffer is not specified, so it is not shared with the bindless descriptors.
		if (DescriptorBufferProperties.bufferlessPushDescriptors == VK_FALSE)
		{
			// The push usage is only valid along with the sampler or resource usage
			const VkBufferUsageFlags PushBufferUsageFlags =
				VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
				VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT |
				VK_BUFFER_USAGE_PUSH_DESCRIPTORS_DESCRIPTOR_BUFFER_BIT_EXT;

			// No size is required for this buffer, give it room for the descriptors of the pushed set
			const uint32 PushDescriptorBufferSize = VulkanBindless::MaxUniformBuffersTotal * GetDescriptorTypeSize(Device, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);

			for (ERHIPipeline Pipeline : MakeFlagsRange(ConfiguredPipelines))
			{
				FPipe& Pipe = Pipes[Pipeline];
				AllocateDescriptorMemory(Pipe.PushDescriptorMemory, PushDescriptorBufferSize, PushBufferUsageFlags);

				ZeroVulkanStruct(Pipe.PushDescriptorBufferHandle, VK_STRUCTURE_TYPE_DESCRIPTOR_BUFFER_BINDING_PUSH_DESCRIPTOR_BUFFER_HANDLE_EXT);
				Pipe.PushDescriptorBufferHandle.buffer = Pipe.PushDescriptorMemory.BufferHandle;

				VkDescriptorBufferBindingInfoEXT& BindingInfo = Pipe.BufferBindingInfo[VulkanBindless::NumBindlessSets];
				ZeroVulkanStruct(BindingInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_BUFFER_BINDING_INFO_EXT);
				BindingInfo.address = Pipe.PushDescriptorMemory.Address;
				BindingInfo.usage = PushBufferUsageFlags;
				AddToPNext(BindingInfo, Pipe.PushDescriptorBufferHandle);
			}

			NumDescriptorBufferBindings = VulkanBindless::NumBindlessSets + 1;
		}
	}

	// Now create the single pipeline layout used by everything
	{
		BindlessDescriptorSetLayouts[VulkanBindless::BindlessSamplerSet] = SamplerState.DescriptorSetLayout;
		BindlessDescriptorSetLayouts[VulkanBindless::BindlessResourceSet] = ResourceState.DescriptorSetLayout;
		BindlessDescriptorSetLayouts[VulkanBindless::BindlessSingleUseUniformBufferSet] = SingleUseUBDescriptorSetLayout;
		check(VulkanBindless::BindlessSingleUseUniformBufferSet < BindlessDescriptorSetLayouts.Num());

		const VkPipelineLayoutCreateInfo PipelineLayoutCreateInfo =
		{
			.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
			.pNext = nullptr,
			.flags = 0,
			.setLayoutCount = (uint32)BindlessDescriptorSetLayouts.Num(),
			.pSetLayouts = BindlessDescriptorSetLayouts.GetData(),
			.pushConstantRangeCount = UE_ARRAY_COUNT(PushConstantRanges),
			.pPushConstantRanges = PushConstantRanges
		};

		checkf((uint32)EPushConstantRangeType::Count == UE_ARRAY_COUNT(PushConstantRanges),
			TEXT("Mismatch between expected push constant range count (%d) and provided array size (%zu)"),
			(uint32)EPushConstantRangeType::Count, UE_ARRAY_COUNT(PushConstantRanges));

		VERIFYVULKANRESULT(VulkanRHI::vkCreatePipelineLayout(DeviceHandle, &PipelineLayoutCreateInfo, VULKAN_CPU_ALLOCATOR, &BindlessPipelineLayout));
		VULKAN_SET_DEBUG_NAME(Device, VK_OBJECT_TYPE_PIPELINE_LAYOUT, BindlessPipelineLayout, TEXT("BindlessPipelineLayout(SetCount=%d)"), VulkanBindless::MaxNumSets);
	}
}

void FVulkanBindlessDescriptorManager::Deinit()
{
	const VkDevice DeviceHandle = Device.GetHandle();

	if (IsSupported())
	{
		VulkanRHI::vkDestroyPipelineLayout(DeviceHandle, BindlessPipelineLayout, VULKAN_CPU_ALLOCATOR);
		BindlessPipelineLayout = VK_NULL_HANDLE;

		auto DestroyBindlessState = [DeviceHandle](BindlessSetState& State)
		{
			if (State.DescriptorSetLayout)
			{
				VulkanRHI::vkDestroyDescriptorSetLayout(DeviceHandle, State.DescriptorSetLayout, VULKAN_CPU_ALLOCATOR);
				State.DescriptorSetLayout = VK_NULL_HANDLE;
			}

			if (State.Allocator)
			{
				delete State.Allocator;
				State.Allocator = nullptr;
			}
		};

		DestroyBindlessState(SamplerState);
		DestroyBindlessState(ResourceState);

		auto DestroyDescriptorMemory = [DeviceHandle](FDescriptorMemory& Memory)
		{
			if (Memory.BufferHandle != VK_NULL_HANDLE)
			{
				VulkanRHI::vkDestroyBuffer(DeviceHandle, Memory.BufferHandle, VULKAN_CPU_ALLOCATOR);
				VulkanRHI::vkUnmapMemory(DeviceHandle, Memory.MemoryHandle);
				VulkanRHI::vkFreeMemory(DeviceHandle, Memory.MemoryHandle, VULKAN_CPU_ALLOCATOR);
				Memory = {};
			}
		};

		for (FPipe& Pipe : Pipes)
		{
			DestroyDescriptorMemory(Pipe.SamplerMemory);
			DestroyDescriptorMemory(Pipe.ResourceMemory);
			DestroyDescriptorMemory(Pipe.PushDescriptorMemory);
		}

		VulkanRHI::vkDestroyDescriptorSetLayout(DeviceHandle, SingleUseUBDescriptorSetLayout, VULKAN_CPU_ALLOCATOR);
		SingleUseUBDescriptorSetLayout = VK_NULL_HANDLE;
	}
}

void FVulkanBindlessDescriptorManager::BindDescriptorBuffers(VkCommandBuffer CommandBuffer, VkPipelineStageFlags SupportedStages, ERHIPipeline Pipeline)
{
	checkf(IsSupported(), TEXT("Trying to BindDescriptorBuffers but bindless is not supported!"));
	check(UseDescriptorBuffers());

	VulkanRHI::vkCmdBindDescriptorBuffersEXT(CommandBuffer, NumDescriptorBufferBindings, Pipes[Pipeline].BufferBindingInfo.GetData());

	VkDeviceSize BufferOffsets[VulkanBindless::NumBindlessSets];
	FMemory::Memzero(BufferOffsets);
	if (SupportedStages & VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)
	{
		VulkanRHI::vkCmdSetDescriptorBufferOffsetsEXT(CommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, BindlessPipelineLayout, 0, VulkanBindless::NumBindlessSets, BufferIndices, BufferOffsets);
	}
	if (SupportedStages & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT)
	{
		VulkanRHI::vkCmdSetDescriptorBufferOffsetsEXT(CommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, BindlessPipelineLayout, 0, VulkanBindless::NumBindlessSets, BufferIndices, BufferOffsets);
	}
	if (SupportedStages & VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR)
	{
		VulkanRHI::vkCmdSetDescriptorBufferOffsetsEXT(CommandBuffer, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, BindlessPipelineLayout, 0, VulkanBindless::NumBindlessSets, BufferIndices, BufferOffsets);
	}
}

void FVulkanBindlessDescriptorManager::RegisterUniformBuffers(FVulkanCommandListContext& Context, VkShaderStageFlags StageFlags, TConstArrayView<VkWriteDescriptorSet> UBDescriptors)
{
	checkf(IsSupported(), TEXT("Trying to RegisterUniformBuffers but bindless is not supported!"));
	check(UBDescriptors.Num() < VulkanBindless::MaxUniformBuffersTotal);
	check(UseDescriptorBuffers());

	const VkPushDescriptorSetInfo PushDescriptorSetInfo =
	{
		.sType = VK_STRUCTURE_TYPE_PUSH_DESCRIPTOR_SET_INFO,
		.pNext = nullptr,
		.stageFlags = StageFlags,
		.layout = BindlessPipelineLayout,
		.set = VulkanBindless::BindlessSingleUseUniformBufferSet,
		.descriptorWriteCount = (uint32)UBDescriptors.Num(),
		.pDescriptorWrites = UBDescriptors.GetData()
	};

	VulkanRHI::vkCmdPushDescriptorSet2KHR(Context.GetCommandBuffer().GetHandle(), &PushDescriptorSetInfo);
}

FRHIDescriptorHandle FVulkanBindlessDescriptorManager::AllocateDescriptor(ERHIDescriptorType DescriptorType)
{
	if (IsSupported())
	{
		INC_DWORD_STAT_BY_FName(GetStatForDescriptorType(DescriptorType).GetName(), 1);

		BindlessSetState& State = GetBindlessState(DescriptorType);
		const FRHIDescriptorHandle DescriptorHandle = State.Allocator->Allocate(DescriptorType);

		// The allocator fails silently when the heap is full, send a clear message
		const bool bIsSamplerHeap = (DescriptorType == ERHIDescriptorType::Sampler);
		checkf(DescriptorHandle.IsValid(), TEXT("Vulkan bindless %s descriptor heap exhausted while allocating a [%s] descriptor (capacity %u). Increase r.Vulkan.Bindless.%s."),
			bIsSamplerHeap ? TEXT("sampler") : TEXT("resource"),
			GetDescriptorTypeString(DescriptorType),
			State.Allocator->GetCapacity(),
			bIsSamplerHeap ? TEXT("MaxSamplerDescriptorCount") : TEXT("MaxResourceDescriptorCount"));

		return DescriptorHandle;
	}

	return FRHIDescriptorHandle();
}

TOptional<FRHIDescriptorAllocation> FVulkanBindlessDescriptorManager::AllocateDescriptors(ERHIDescriptorTypeMask TypeMask, uint32 DescriptorCount)
{
	if (IsSupported())
	{
		BindlessSetState& State = GetBindlessState(TypeMask);
		if (State.Allocator->HandlesAllocations(TypeMask))
		{
			return State.Allocator->Allocate(DescriptorCount);
		}
	}

	return TOptional<FRHIDescriptorAllocation>();
}

void FVulkanBindlessDescriptorManager::FreeDescriptor(FRHIDescriptorHandle DescriptorHandle)
{
	if (DescriptorHandle.IsValid())
	{
		DEC_DWORD_STAT_BY_FName(GetStatForDescriptorType(DescriptorHandle.GetType()).GetName(), 1);

		BindlessSetState& State = GetBindlessState(DescriptorHandle.GetType());
		State.Allocator->Free(DescriptorHandle);

		if (UseDescriptorBuffers())
		{
			const uint32 ByteOffset = DescriptorHandle.GetIndex() * State.DescriptorSize;
			FMemory::Memzero(&State.CPUDescriptorMemory[ByteOffset], State.DescriptorSize); // easier for debugging for now
		}
	}
}

void FVulkanBindlessDescriptorManager::FreeDescriptors(FRHIDescriptorAllocation Allocation, ERHIDescriptorTypeMask TypeMask)
{
	if (Allocation.Count > 0)
	{
		BindlessSetState& State = GetBindlessState(TypeMask);
		State.Allocator->Free(Allocation);

		if (UseDescriptorBuffers())
		{
			const uint32 ByteOffset = Allocation.StartIndex * State.DescriptorSize;
			FMemory::Memzero(&State.CPUDescriptorMemory[ByteOffset], State.DescriptorSize * Allocation.Count); // easier for debugging for now
		}
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptorInternal(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkDescriptorDataEXT DescriptorData, bool bImmediateUpdate)
{
	check(UseDescriptorBuffers());
	checkf(DescriptorHandle.IsValid(), TEXT("Attempting to update invalid descriptor handle!"));

	const VkDescriptorType DescriptorType = GetVkDescriptorTypeFromUEDescriptorType(DescriptorHandle.GetType());

	BindlessSetState& State = GetBindlessState(DescriptorHandle.GetType());
	const uint32 ByteOffset = DescriptorHandle.GetIndex() * State.DescriptorSize;
	checkSlow(State.DescriptorTypes.Contains(DescriptorType));

	uint8* const CPUDescriptor = &State.CPUDescriptorMemory[ByteOffset];

	VkDescriptorGetInfoEXT Info;
	ZeroVulkanStruct(Info, VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT);
	Info.type = DescriptorType;
	Info.data = DescriptorData;
	VulkanRHI::vkGetDescriptorEXT(Device.GetHandle(), &Info, GetDescriptorTypeSize(Device, DescriptorType), CPUDescriptor);

	WriteDescriptorData(Contexts, State, ByteOffset, bImmediateUpdate, [CPUDescriptor, DescriptorSize = State.DescriptorSize](uint8* Dest)
	{
		FMemory::Memcpy(Dest, CPUDescriptor, DescriptorSize);
	});
}

void FVulkanBindlessDescriptorManager::UpdateDescriptor(FRHIDescriptorHandle DescriptorHandle, VkSampler VulkanSampler)
{
	if (IsSupported())
	{
		check(UseDescriptorBuffers());
		VkDescriptorDataEXT DescriptorData;
		DescriptorData.pSampler = &VulkanSampler;
		UpdateDescriptorInternal({}, DescriptorHandle, DescriptorData, true);
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkImageView ImageView, bool bIsDepthStencil, bool bImmediateUpdate)
{
	if (IsSupported())
	{
		check(UseDescriptorBuffers());
		CheckDescriptorHandleType(DescriptorHandle, ERHIDescriptorTypeMask::TextureSRV | ERHIDescriptorTypeMask::TextureUAV);

		VkDescriptorImageInfo DescriptorImageInfo;
		DescriptorImageInfo.sampler = VK_NULL_HANDLE;
		DescriptorImageInfo.imageView = ImageView;
		DescriptorImageInfo.imageLayout =
			DescriptorHandle.GetType() == ERHIDescriptorType::TextureUAV
			? VK_IMAGE_LAYOUT_GENERAL
			: (bIsDepthStencil ? VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

		VkDescriptorDataEXT DescriptorData;
		DescriptorData.pSampledImage = &DescriptorImageInfo;  // same pointer for storage, it's a union
		UpdateDescriptorInternal(Contexts, DescriptorHandle, DescriptorData, bImmediateUpdate);
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkBuffer VulkanBuffer, VkDeviceSize BufferOffset, VkDeviceSize BufferSize, bool bImmediateUpdate)
{
	if (IsSupported())
	{
		const VkBufferDeviceAddressInfo BufferInfo =
		{
			.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
			.pNext = nullptr,
			.buffer = VulkanBuffer
		};
		const VkDeviceAddress BufferAddress = VulkanRHI::vkGetBufferDeviceAddressKHR(Device.GetHandle(), &BufferInfo);

		if (UseDescriptorBuffers())
		{
			CheckDescriptorHandleType(DescriptorHandle, ERHIDescriptorTypeMask::CBV | ERHIDescriptorTypeMask::BufferSRV | ERHIDescriptorTypeMask::BufferUAV);
			UpdateDescriptor(Contexts, DescriptorHandle, BufferAddress + BufferOffset, BufferSize, bImmediateUpdate);
		}
		else
		{
			CheckDescriptorHandleType(DescriptorHandle, ERHIDescriptorTypeMask::CBV | ERHIDescriptorTypeMask::BufferSRV | ERHIDescriptorTypeMask::BufferUAV | ERHIDescriptorTypeMask::AccelerationStructure);
			check(UseDescriptorHeaps());

			const VkDeviceAddressRangeEXT DeviceAddressRange = {
				.address = BufferAddress + BufferOffset,
				.size = BufferSize
			};

			UpdateDescriptor(Contexts, DescriptorHandle, DeviceAddressRange, bImmediateUpdate);
		}
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkDeviceAddress BufferAddress, VkDeviceSize BufferSize, bool bImmediateUpdate)
{
	if (IsSupported())
	{
		CheckDescriptorHandleType(DescriptorHandle, ERHIDescriptorTypeMask::BufferSRV | ERHIDescriptorTypeMask::CBV | ERHIDescriptorTypeMask::BufferUAV);

		if (UseDescriptorBuffers())
		{
			VkDescriptorAddressInfoEXT AddressInfo;
			ZeroVulkanStruct(AddressInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_ADDRESS_INFO_EXT);
			AddressInfo.address = BufferAddress;
			AddressInfo.range = BufferSize;

			VkDescriptorDataEXT DescriptorData;
			DescriptorData.pStorageBuffer = &AddressInfo;  // same pointer for uniform, it's a union
			UpdateDescriptorInternal(Contexts, DescriptorHandle, DescriptorData, bImmediateUpdate);
		}
		else
		{
			check(UseDescriptorHeaps());

			const VkDeviceAddressRangeEXT DeviceAddressRange = {
				.address = BufferAddress,
				.size = BufferSize
			};

			UpdateDescriptor(Contexts, DescriptorHandle, DeviceAddressRange, bImmediateUpdate);
		}
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, const VkBufferViewCreateInfo& ViewInfo, bool bImmediateUpdate)
{
	if (IsSupported())
	{
		CheckDescriptorHandleType(DescriptorHandle, ERHIDescriptorTypeMask::TypedBufferSRV | ERHIDescriptorTypeMask::TypedBufferUAV);

		// :todo-jn: start caching buffer addresses in resources to avoid the extra call
		const VkBufferDeviceAddressInfo BufferInfo = {
			.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
			.pNext = nullptr,
			.buffer = ViewInfo.buffer
		};
		const VkDeviceAddress BufferAddress = VulkanRHI::vkGetBufferDeviceAddressKHR(Device.GetHandle(), &BufferInfo);

		if (UseDescriptorBuffers())
		{
			VkDescriptorAddressInfoEXT AddressInfo;
			ZeroVulkanStruct(AddressInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_ADDRESS_INFO_EXT);
			AddressInfo.address = BufferAddress + ViewInfo.offset;
			AddressInfo.range = ViewInfo.range;
			AddressInfo.format = ViewInfo.format;

			VkDescriptorDataEXT DescriptorData;
			DescriptorData.pUniformTexelBuffer = &AddressInfo;  // same pointer for storage, it's a union
			UpdateDescriptorInternal(Contexts, DescriptorHandle, DescriptorData, bImmediateUpdate);
		}
		else
		{
			check(UseDescriptorHeaps());

			const VkTexelBufferDescriptorInfoEXT TexelBufferDescriptorInfo = {
				.sType = VK_STRUCTURE_TYPE_TEXEL_BUFFER_DESCRIPTOR_INFO_EXT,
				.pNext = nullptr,
				.format = ViewInfo.format,
				.addressRange = {
					.address = BufferAddress + ViewInfo.offset,
					.size = ViewInfo.range
				}
			};

			UpdateDescriptor(Contexts, DescriptorHandle, TexelBufferDescriptorInfo, bImmediateUpdate);
		}
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkAccelerationStructureKHR AccelerationStructure, bool bImmediateUpdate)
{
	if (IsSupported())
	{
		check(UseDescriptorBuffers());

		// :todo-jn: start caching AccelerationStructure in resources to avoid the extra call
		VkAccelerationStructureDeviceAddressInfoKHR AccelerationStructureDeviceAddressInfo;
		ZeroVulkanStruct(AccelerationStructureDeviceAddressInfo, VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR);
		AccelerationStructureDeviceAddressInfo.accelerationStructure = AccelerationStructure;
		const VkDeviceAddress BufferAddress = VulkanRHI::vkGetAccelerationStructureDeviceAddressKHR(Device.GetHandle(), &AccelerationStructureDeviceAddressInfo);

		VkDescriptorDataEXT DescriptorData;
		DescriptorData.accelerationStructure = BufferAddress;
		UpdateDescriptorInternal(Contexts, DescriptorHandle, DescriptorData, bImmediateUpdate);
	}
}


void FVulkanBindlessDescriptorManager::UpdateDescriptor(FRHIDescriptorHandle DescriptorHandle, const VkSamplerCreateInfo& SamplerCreateInfo)
{
	if (IsSupported())
	{
		check(UseDescriptorHeaps());

		const uint32 ByteOffset = DescriptorHandle.GetIndex() * SamplerState.DescriptorSize;

		WriteDescriptorData({}, SamplerState, ByteOffset, true, [this, &SamplerCreateInfo](uint8* Dest)
		{
			const VkHostAddressRangeEXT HostAddressRangeEXT = {
				.address = Dest,
				.size = SamplerState.DescriptorSize
			};

			VERIFYVULKANRESULT(VulkanRHI::vkWriteSamplerDescriptorsEXT(Device.GetHandle(), 1 /*samplerCount*/, &SamplerCreateInfo, &HostAddressRangeEXT));
		});
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptorInternal(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, const VkResourceDescriptorDataEXT& DescriptorData, bool bImmediateUpdate)
{
	if (IsSupported())
	{
		check(UseDescriptorHeaps());

		const VkResourceDescriptorInfoEXT ResourceDescriptorInfo = {
			.sType = VK_STRUCTURE_TYPE_RESOURCE_DESCRIPTOR_INFO_EXT,
			.pNext = nullptr,
			.type = GetVkDescriptorTypeFromUEDescriptorType(DescriptorHandle.GetType()),
			.data = DescriptorData
		};

		const uint32 ByteOffset = DescriptorHandle.GetIndex() * ResourceState.DescriptorSize;

		WriteDescriptorData(Contexts, ResourceState, ByteOffset, bImmediateUpdate, [this, &ResourceDescriptorInfo](uint8* Dest)
		{
			const VkHostAddressRangeEXT HostAddressRangeEXT = {
				.address = Dest,
				.size = ResourceState.DescriptorSize
			};

			VERIFYVULKANRESULT(VulkanRHI::vkWriteResourceDescriptorsEXT(Device.GetHandle(), 1 /*resourceCount*/, &ResourceDescriptorInfo, &HostAddressRangeEXT));
		});
	}
}

void FVulkanBindlessDescriptorManager::ClearDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, bool bImmediateUpdate)
{
	if (IsSupported())
	{
		BindlessSetState& State = GetBindlessState(DescriptorHandle.GetType());
		const uint32 ByteOffset = DescriptorHandle.GetIndex() * State.DescriptorSize;

		if (UseDescriptorBuffers())
		{
			FMemory::Memzero(&State.CPUDescriptorMemory[ByteOffset], State.DescriptorSize);
		}

		WriteDescriptorData(Contexts, State, ByteOffset, bImmediateUpdate, [DescriptorSize = State.DescriptorSize](uint8* Dest)
		{
			FMemory::Memzero(Dest, DescriptorSize);
		});
	}
}

void FVulkanBindlessDescriptorManager::WriteDescriptorData(const FVulkanContextArray& Contexts, BindlessSetState& State, uint32 ByteOffset, bool bImmediateUpdate, TFunctionRef<void(uint8*)> WriteData)
{
	TArray<uint8, TInlineAllocator<256>> Descriptor;
	Descriptor.SetNumUninitialized(State.DescriptorSize);
	WriteData(Descriptor.GetData());

	for (ERHIPipeline Pipeline : MakeFlagsRange(ConfiguredPipelines))
	{
		FVulkanCommandListContext* Context = Contexts[Pipeline];

		// :todo-jn:  Hack to avoid barriers/copies in renderpasses
		const bool bIsInsideRenderPass = Context && Context->GetCommandBuffer().IsInsideRenderPass();

		// A pipe without a context in this command has no stream position to order the write against, so it is written directly.
		if (bImmediateUpdate || bIsInsideRenderPass || !Context)
		{
			FMemory::Memcpy(&GetPipeMemory(Pipeline, State).MappedPointer[ByteOffset], Descriptor.GetData(), State.DescriptorSize);
		}
		else
		{
			GetPendingHeapUpdates(Context->GetPendingDescriptorUpdates(), State).Add(ByteOffset, Descriptor);
		}
	}
}

void FVulkanBindlessDescriptorManager::CopyPendingDescriptors(FVulkanCommandListContext& Context, VkBuffer DstBuffer, uint32 DescriptorSize, const FVulkanPendingDescriptorUpdates::FHeapUpdates& HeapUpdates)
{
	const int32 NumUpdates = HeapUpdates.ByteOffsets.Num();
	if (NumUpdates > 0)
	{
		VulkanRHI::FStagingBuffer* StagingBuffer = Device.GetStagingManager().AcquireBuffer(NumUpdates * DescriptorSize);
		uint8* const StagingData = (uint8*)StagingBuffer->GetMappedPointer();

		// Regions of one copy must not overlap, so only the last write to each slot is kept.
		TSet<uint32, DefaultKeyFuncs<uint32>, TInlineSetAllocator<64>> WrittenOffsets;
		TArray<VkBufferCopy, TInlineAllocator<64>> Regions;
		for (int32 Index = NumUpdates - 1; Index >= 0; --Index)
		{
			const uint32 ByteOffset = HeapUpdates.ByteOffsets[Index];

			bool bAlreadyWritten = false;
			WrittenOffsets.Add(ByteOffset, &bAlreadyWritten);
			if (!bAlreadyWritten)
			{
				const uint32 StagingOffset = Regions.Num() * DescriptorSize;
				FMemory::Memcpy(&StagingData[StagingOffset], &HeapUpdates.Descriptors[Index * DescriptorSize], DescriptorSize);

				Regions.Add({
					.srcOffset = StagingOffset,
					.dstOffset = ByteOffset,
					.size = DescriptorSize
				});
			}
		}

		VulkanRHI::vkCmdCopyBuffer(Context.GetCommandBuffer().GetHandle(), StagingBuffer->GetHandle(), DstBuffer, Regions.Num(), Regions.GetData());

		Device.GetStagingManager().ReleaseBuffer(&Context, StagingBuffer);
	}
}

void FVulkanBindlessDescriptorManager::FlushPendingDescriptorUpdates(FVulkanCommandListContext& Context, FVulkanPendingDescriptorUpdates& PendingDescriptorUpdates)
{
	if (!PendingDescriptorUpdates.IsEmpty())
	{
		FVulkanCommandBuffer& CommandBuffer = Context.GetCommandBuffer();
		check(!CommandBuffer.IsInsideRenderPass());

		const ERHIPipeline Pipeline = Context.GetPipeline();
		const VkAccessFlags2 DescriptorReadAccess = UseDescriptorHeaps() ? VK_ACCESS_2_RESOURCE_HEAP_READ_BIT_EXT : VK_ACCESS_2_DESCRIPTOR_BUFFER_READ_BIT_EXT;

		VkMemoryBarrier2 MemoryBarrier = {
			.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
			.pNext = nullptr,
			.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
			.srcAccessMask = DescriptorReadAccess | VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
			.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
			.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT
		};

		VkDependencyInfo DependencyInfo;
		ZeroVulkanStruct(DependencyInfo, VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
		DependencyInfo.memoryBarrierCount = 1;
		DependencyInfo.pMemoryBarriers = &MemoryBarrier;
		VulkanRHI::vkCmdPipelineBarrier2KHR(CommandBuffer.GetHandle(), &DependencyInfo);

		CopyPendingDescriptors(Context, Pipes[Pipeline].SamplerMemory.BufferHandle, SamplerState.DescriptorSize, PendingDescriptorUpdates.Samplers);
		CopyPendingDescriptors(Context, Pipes[Pipeline].ResourceMemory.BufferHandle, ResourceState.DescriptorSize, PendingDescriptorUpdates.Resources);

		MemoryBarrier.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
		MemoryBarrier.srcAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
		MemoryBarrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
		MemoryBarrier.dstAccessMask = DescriptorReadAccess;
		VulkanRHI::vkCmdPipelineBarrier2KHR(CommandBuffer.GetHandle(), &DependencyInfo);

		PendingDescriptorUpdates.Reset();
	}
}

TConstArrayView<VkDescriptorSetAndBindingMappingEXT> FVulkanBindlessDescriptorManager::GetBindingMappings(EShaderFrequency Frequency, bool bHasGlobals) const
{
	if (UseDescriptorBuffers())
	{
		return {};
	}

	if (IsValidGraphicsFrequency(Frequency))
	{
		return bHasGlobals ? GraphicsBindingMappingsWithPushAddr[Frequency] : GraphicsBindingMappings[Frequency];
	}
	else if ((Frequency == SF_Compute) || (Frequency == SF_RayGen))
	{
		return bHasGlobals ? ComputeBindingMappingsWithPushAddr : ComputeBindingMappings;
	}
	else
	{
		return HeapOnlyBindingMappings;
	}
}
