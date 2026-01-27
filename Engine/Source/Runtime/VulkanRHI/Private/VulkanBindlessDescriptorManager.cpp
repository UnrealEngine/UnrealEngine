// Copyright Epic Games, Inc. All Rights Reserved.

#include "VulkanBindlessDescriptorManager.h"
#include "VulkanRHIPrivate.h"
#include "VulkanContext.h"
#include "VulkanDevice.h"

int32 GVulkanBindlessMaxSamplerDescriptorCount = 2048;
static FAutoConsoleVariableRef CVarVulkanBindlessMaxSamplerDescriptorCount(
	TEXT("r.Vulkan.Bindless.MaxSamplerDescriptorCount"),
	GVulkanBindlessMaxSamplerDescriptorCount,
	TEXT("Maximum bindless sampler descriptor count"),
	ECVF_ReadOnly
);

int32 GVulkanBindlessMaxSampledImageDescriptorCount = 256 * 1024;
static FAutoConsoleVariableRef CVarVulkanBindlessMaxSampledImageCount(
	TEXT("r.Vulkan.Bindless.MaxResourceSampledImageCount"),
	GVulkanBindlessMaxSampledImageDescriptorCount,
	TEXT("Maximum bindless Sampled Image descriptor count"),
	ECVF_ReadOnly
);

int32 GVulkanBindlessMaxStorageImageDescriptorCount = 64 * 1024;
static FAutoConsoleVariableRef CVarVulkanBindlessMaxStorageImageCount(
	TEXT("r.Vulkan.Bindless.MaxResourceStorageImageCount"),
	GVulkanBindlessMaxStorageImageDescriptorCount,
	TEXT("Maximum bindless Storage Image descriptor count"),
	ECVF_ReadOnly
);

int32 GVulkanBindlessMaxUniformTexelBufferDescriptorCount = 64 * 1024;
static FAutoConsoleVariableRef CVarVulkanBindlessMaxUniformTexelBufferCount(
	TEXT("r.Vulkan.Bindless.MaxResourceUniformTexelBufferCount"),
	GVulkanBindlessMaxUniformTexelBufferDescriptorCount,
	TEXT("Maximum bindless Uniform Texel Buffer descriptor count"),
	ECVF_ReadOnly
);

int32 GVulkanBindlessMaxStorageTexelBufferDescriptorCount = 64 * 1024;
static FAutoConsoleVariableRef CVarVulkanBindlessMaxStorageTexelBufferCount(
	TEXT("r.Vulkan.Bindless.MaxResourceStorageTexelBufferCount"),
	GVulkanBindlessMaxStorageTexelBufferDescriptorCount,
	TEXT("Maximum bindless Storage Texel Buffer descriptor count"),
	ECVF_ReadOnly
);

int32 GVulkanBindlessMaxUniformBufferDescriptorCount = 64 * 1024;
static FAutoConsoleVariableRef CVarVulkanBindlessMaxUniformBufferCount(
	TEXT("r.Vulkan.Bindless.MaxResourceUniformBufferCount"),
	GVulkanBindlessMaxUniformBufferDescriptorCount,
	TEXT("Maximum bindless Uniform Buffer descriptor count"),
	ECVF_ReadOnly
);

int32 GVulkanBindlessMaxStorageBufferDescriptorCount = 64 * 1024;
static FAutoConsoleVariableRef CVarVulkanBindlessMaxStorageBufferCount(
	TEXT("r.Vulkan.Bindless.MaxResourceStorageBufferCount"),
	GVulkanBindlessMaxStorageBufferDescriptorCount,
	TEXT("Maximum bindless Storage Buffer descriptor count"),
	ECVF_ReadOnly
);

int32 GVulkanBindlessMaxAccelerationStructureDescriptorCount = 64 * 1024;
static FAutoConsoleVariableRef CVarVulkanBindlessMaxAccelerationStructureCount(
	TEXT("r.Vulkan.Bindless.MaxResourceAccelerationStructureCount"),
	GVulkanBindlessMaxAccelerationStructureDescriptorCount,
	TEXT("Maximum bindless Acceleration Structure descriptor count"),
	ECVF_ReadOnly
);

DECLARE_STATS_GROUP(TEXT("Vulkan Bindless"), STATGROUP_VulkanBindless, STATCAT_Advanced);

DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Descriptors Allocated"), STAT_VulkanBindlessDescriptorsAllocated, STATGROUP_VulkanBindless);

DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("Sampler Descriptors Allocated"),               STAT_VulkanBindlessSamplerDescriptorsAllocated,               STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("SampledImage Descriptors Allocated"),          STAT_VulkanBindlessSampledImageDescriptorsAllocated,          STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("StorageImage Descriptors Allocated"),          STAT_VulkanBindlessStorageImageDescriptorsAllocated,          STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("UniformTexelBuffer Descriptors Allocated"),    STAT_VulkanBindlessUniformTexelBufferDescriptorsAllocated,    STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("StorageTexelBuffer Descriptors Allocated"),    STAT_VulkanBindlessStorageTexelBufferDescriptorsAllocated,    STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("UniformBuffer Descriptors Allocated"),         STAT_VulkanBindlessUniformBufferDescriptorsAllocated,         STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("StorageBuffer Descriptors Allocated"),         STAT_VulkanBindlessStorageBufferDescriptorsAllocated,         STATGROUP_VulkanBindless);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("AccelerationStructure Descriptors Allocated"), STAT_VulkanBindlessAccelerationStructureDescriptorsAllocated, STATGROUP_VulkanBindless);

DECLARE_DWORD_COUNTER_STAT(TEXT("Write Per Frame"), STAT_VulkanBindlessWritePerFrame, STATGROUP_VulkanBindless);

static TStatId GetStatForDescriptorType(VkDescriptorType DescriptorType)
{
	switch (DescriptorType)
	{
	case VK_DESCRIPTOR_TYPE_SAMPLER:                    return GET_STATID(STAT_VulkanBindlessSamplerDescriptorsAllocated);
	case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:              return GET_STATID(STAT_VulkanBindlessSampledImageDescriptorsAllocated);
	case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:              return GET_STATID(STAT_VulkanBindlessStorageImageDescriptorsAllocated);
	case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:       return GET_STATID(STAT_VulkanBindlessUniformTexelBufferDescriptorsAllocated);
	case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:       return GET_STATID(STAT_VulkanBindlessStorageTexelBufferDescriptorsAllocated);
	case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:             return GET_STATID(STAT_VulkanBindlessUniformBufferDescriptorsAllocated);
	case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:             return GET_STATID(STAT_VulkanBindlessStorageBufferDescriptorsAllocated);
	case VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR: return GET_STATID(STAT_VulkanBindlessAccelerationStructureDescriptorsAllocated);
	default: checkNoEntry();
	}

	return {};
}

static constexpr uint8 GetIndexForDescriptorType(VkDescriptorType DescriptorType)
{
	switch (DescriptorType)
	{
	case VK_DESCRIPTOR_TYPE_SAMPLER:                    return VulkanBindless::BindlessSamplerSet;
	case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:              return VulkanBindless::BindlessSampledImageSet;
	case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:              return VulkanBindless::BindlessStorageImageSet;
	case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:       return VulkanBindless::BindlessUniformTexelBufferSet;
	case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:       return VulkanBindless::BindlessStorageTexelBufferSet;
	case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:             return VulkanBindless::BindlessStorageBufferSet;
	case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:             return VulkanBindless::BindlessUniformBufferSet;
	case VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR: return VulkanBindless::BindlessAccelerationStructureSet;
	default: checkNoEntry();
	}

	return VulkanBindless::MaxNumSets;
}

static constexpr uint8 GetIndexForDescriptorType(ERHIDescriptorType DescriptorType)
{
	switch (DescriptorType)
	{
	case ERHIDescriptorType::Sampler:               return VulkanBindless::BindlessSamplerSet;
	case ERHIDescriptorType::TextureSRV:            return VulkanBindless::BindlessSampledImageSet;
	case ERHIDescriptorType::TextureUAV:            return VulkanBindless::BindlessStorageImageSet;
	case ERHIDescriptorType::TypedBufferSRV:        return VulkanBindless::BindlessUniformTexelBufferSet;
	case ERHIDescriptorType::TypedBufferUAV:        return VulkanBindless::BindlessStorageTexelBufferSet;
	case ERHIDescriptorType::BufferUAV:             return VulkanBindless::BindlessStorageBufferSet;
	case ERHIDescriptorType::BufferSRV:             return VulkanBindless::BindlessUniformBufferSet;
	case ERHIDescriptorType::CBV:                   return VulkanBindless::BindlessUniformBufferSet;
	case ERHIDescriptorType::AccelerationStructure: return VulkanBindless::BindlessAccelerationStructureSet;
	default: checkNoEntry();
	}

	return VulkanBindless::MaxNumSets;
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
	default: checkNoEntry();
	}
	return 0;
}


static inline uint32 GetInitialDescriptorCount(VkDescriptorType DescriptorType)
{
	switch (DescriptorType)
	{
	case VK_DESCRIPTOR_TYPE_SAMPLER:                    return GVulkanBindlessMaxSamplerDescriptorCount;
	case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:              return GVulkanBindlessMaxSampledImageDescriptorCount;
	case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:              return GVulkanBindlessMaxStorageImageDescriptorCount;
	case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:       return GVulkanBindlessMaxUniformTexelBufferDescriptorCount;
	case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:       return GVulkanBindlessMaxStorageTexelBufferDescriptorCount;
	case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:             return GVulkanBindlessMaxUniformBufferDescriptorCount;
	case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:             return GVulkanBindlessMaxStorageBufferDescriptorCount;
	case VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR: return GVulkanBindlessMaxAccelerationStructureDescriptorCount;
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
	if (Device.HasUnifiedMemory() || (FVulkanPlatform::SupportsDeviceLocalHostVisibleWithNoPenalty(Device.GetVendorId()) &&
		Device.GetDeviceMemoryManager().SupportsMemoryType(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)))
	{
		return VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
	}

	return VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
}

inline FVulkanBindlessDescriptorManager::BindlessSetState& FVulkanBindlessDescriptorManager::GetBindlessState(ERHIDescriptorType DescriptorType)
{
	const uint8 SetIndex = GetIndexForDescriptorType(DescriptorType);
	check(SetIndex < VulkanBindless::NumBindlessSets);
	return BindlessSetStates[SetIndex];
}

inline FVulkanBindlessDescriptorManager::BindlessSetState& FVulkanBindlessDescriptorManager::GetBindlessState(VkDescriptorType DescriptorType)
{
	const uint8 SetIndex = GetIndexForDescriptorType(DescriptorType);
	check(SetIndex < VulkanBindless::NumBindlessSets);
	return BindlessSetStates[SetIndex];
}

// Check all the requirements to be running in Bindless using Descriptor Buffers
static bool VerifySupport(FVulkanDevice& Device, ERHIBindlessConfiguration BindlessConfig)
{
	if (BindlessConfig == ERHIBindlessConfiguration::Disabled)
	{
		return false;
	}

	if (BindlessConfig > ERHIBindlessConfiguration::RayTracing)
	{
		const VkPhysicalDeviceProperties& GpuProps = Device.GetDeviceProperties();
		const FOptionalVulkanDeviceExtensions& OptionalDeviceExtensions = Device.GetOptionalExtensions();
		const VkPhysicalDeviceDescriptorBufferPropertiesEXT& DescriptorBufferProperties = Device.GetOptionalExtensionProperties().DescriptorBufferProps;

		const bool bMeetsExtensionsRequirements =
			OptionalDeviceExtensions.HasEXTDescriptorIndexing &&
			OptionalDeviceExtensions.HasBufferDeviceAddress &&
			OptionalDeviceExtensions.HasEXTDescriptorBuffer;

		if (bMeetsExtensionsRequirements)
		{
			const bool bMeetsPropertiesRequirements =
				(GpuProps.limits.maxBoundDescriptorSets >= VulkanBindless::MaxNumSets) &&
				(DescriptorBufferProperties.maxDescriptorBufferBindings >= VulkanBindless::MaxNumSets) &&
				(DescriptorBufferProperties.maxResourceDescriptorBufferBindings >= VulkanBindless::NumBindlessSets) &&
				(DescriptorBufferProperties.maxSamplerDescriptorBufferBindings >= 1) &&
				Device.GetDeviceMemoryManager().SupportsMemoryType(GetDescriptorBufferMemoryType(Device));

			if (bMeetsPropertiesRequirements)
			{
				extern TAutoConsoleVariable<int32> GDynamicGlobalUBs;
				if (GDynamicGlobalUBs->GetInt() != 0)
				{
					UE_LOG(LogRHI, Warning, TEXT("Dynamic Uniform Buffers are enabled, but they will not be used with Vulkan bindless."));
				}

				extern int32 GVulkanEnableDefrag;
				if (GVulkanEnableDefrag != 0)  // :todo-jn: to be turned back on with new defragger
				{
					UE_LOG(LogRHI, Warning, TEXT("Memory defrag is enabled, but it will not be used with Vulkan bindless."));
					GVulkanEnableDefrag = 0;
				}

				return true;
			}
			else
			{
				UE_LOG(LogRHI, Warning, TEXT("Bindless descriptor were requested but NOT enabled because of insufficient property support."));
			}
		}
		else
		{
			UE_LOG(LogRHI, Warning, TEXT("Bindless descriptor were requested but NOT enabled because of missing extension support."));
		}
	}
	else
	{
		UE_LOG(LogRHI, Warning, TEXT("Bindless in Vulkan must currently be fully enabled (all samplers and resources) or fully disabled."));
	}

	return false;
}


FVulkanBindlessDescriptorManager::FVulkanBindlessDescriptorManager(FVulkanDevice& InDevice)
	: Device(InDevice)
{
	FMemory::Memzero(BufferBindingInfo);
	for (uint32 Index = 0; Index < VulkanBindless::MaxNumSets; Index++)
	{
		BufferIndices[Index] = Index;
	}
}

FVulkanBindlessDescriptorManager::~FVulkanBindlessDescriptorManager()
{
	checkf(BindlessPipelineLayout == VK_NULL_HANDLE, TEXT("DeInit() was not called on FVulkanBindlessDescriptorManager!"));
}

void FVulkanBindlessDescriptorManager::Init()
{
	Configuration = RHIGetRuntimeBindlessConfiguration(GMaxRHIShaderPlatform);

	if (!VerifySupport(Device, Configuration))
	{
		Configuration = ERHIBindlessConfiguration::Disabled;
		return;
	}

	const VkDevice DeviceHandle = Device.GetHandle();
	const VkPhysicalDeviceDescriptorBufferPropertiesEXT& DescriptorBufferProperties = Device.GetOptionalExtensionProperties().DescriptorBufferProps;

	const VkBufferUsageFlags BufferUsageFlags = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT;

	// Create the dummy layout for unsupported descriptor types
	{
		VkDescriptorSetLayoutCreateInfo EmptyDescriptorSetLayoutCreateInfo;
		ZeroVulkanStruct(EmptyDescriptorSetLayoutCreateInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
		EmptyDescriptorSetLayoutCreateInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT;
		VERIFYVULKANRESULT(VulkanRHI::vkCreateDescriptorSetLayout(DeviceHandle, &EmptyDescriptorSetLayoutCreateInfo, VULKAN_CPU_ALLOCATOR, &EmptyDescriptorSetLayout));
	}

	{
		auto InitBindlessSetState = [this](VkDescriptorType DescriptorType)
		{
			BindlessSetState& OutState = GetBindlessState(DescriptorType);

			OutState.DescriptorTypes.Add(DescriptorType);

			OutState.DescriptorSize = FMath::Max(OutState.DescriptorSize, GetDescriptorTypeSize(Device, DescriptorType));
			checkf((OutState.DescriptorSize > 0), TEXT("Descriptor Type [%s] returned an invalid descriptor size!"), VK_TYPE_TO_STRING(VkDescriptorType, DescriptorType));

			OutState.DescriptorCapacity += GetInitialDescriptorCount(DescriptorType);
			checkf((OutState.DescriptorCapacity > 0), TEXT("Descriptor Type [%s] returned an invalid descriptor count!"), VK_TYPE_TO_STRING(VkDescriptorType, DescriptorType));
		};

		// Go through all the supported descriptor types in bindless
		InitBindlessSetState(VK_DESCRIPTOR_TYPE_SAMPLER);
		InitBindlessSetState(VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
		InitBindlessSetState(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
		InitBindlessSetState(VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER);
		InitBindlessSetState(VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER);
		InitBindlessSetState(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
		InitBindlessSetState(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);

		// Create a dummy buffer for acceleration structures when they aren't supported (or ray tracing is disabled)
		if (Device.GetOptionalExtensions().HasRaytracingExtensions())
		{
			InitBindlessSetState(VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR);
		}
		else
		{
			BindlessSetState& State = GetBindlessState(VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR);
			State.DescriptorTypes.Add(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
			State.DescriptorSize = GetDescriptorTypeSize(Device, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
			State.DescriptorCapacity = 16;
		}

		// Fill the DescriptorSetLayout for a BindlessSetState
		auto CreateDescriptorSetLayout = [&, &DeviceRef=Device](const BindlessSetState& State)
		{
			if (State.DescriptorTypes.Num() == 0)
			{
				return EmptyDescriptorSetLayout;
			}
			else
			{
				VkDescriptorSetLayoutBinding DescriptorSetLayoutBinding;
				DescriptorSetLayoutBinding.binding = 0;
				DescriptorSetLayoutBinding.descriptorCount = State.DescriptorCapacity;  // todo-jn: resizable
				DescriptorSetLayoutBinding.stageFlags = VK_SHADER_STAGE_ALL;
				DescriptorSetLayoutBinding.pImmutableSamplers = nullptr; // todo-jn: ImmutableSamplers

				// These flags are implied with descriptor_buffer: VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT,VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT
				// :todo-jn: add support for VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT when drivers are fixed to allow for buffers to grow
				const VkDescriptorBindingFlags DescriptorBindingFlags = 0; // VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT;

				VkDescriptorSetLayoutBindingFlagsCreateInfo DescriptorSetLayoutBindingFlagsCreateInfo;
				ZeroVulkanStruct(DescriptorSetLayoutBindingFlagsCreateInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO);
				DescriptorSetLayoutBindingFlagsCreateInfo.bindingCount = 1;
				DescriptorSetLayoutBindingFlagsCreateInfo.pBindingFlags = &DescriptorBindingFlags;

				VkDescriptorSetLayoutCreateInfo DescriptorSetLayoutCreateInfo;
				ZeroVulkanStruct(DescriptorSetLayoutCreateInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
				DescriptorSetLayoutCreateInfo.pBindings = &DescriptorSetLayoutBinding;
				DescriptorSetLayoutCreateInfo.bindingCount = 1;
				DescriptorSetLayoutCreateInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT;
				DescriptorSetLayoutCreateInfo.pNext = &DescriptorSetLayoutBindingFlagsCreateInfo;

				VkMutableDescriptorTypeCreateInfoEXT MutableDescriptorTypeCreateInfo;
				VkMutableDescriptorTypeListEXT MutableDescriptorTypeList;
				if (State.DescriptorTypes.Num() == 1)
				{
					DescriptorSetLayoutBinding.descriptorType = State.DescriptorTypes[0];
				}
				else
				{
					DescriptorSetLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_MUTABLE_EXT;

					MutableDescriptorTypeList.descriptorTypeCount = State.DescriptorTypes.Num();
					MutableDescriptorTypeList.pDescriptorTypes = State.DescriptorTypes.GetData();

					ZeroVulkanStruct(MutableDescriptorTypeCreateInfo, VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT);
					MutableDescriptorTypeCreateInfo.mutableDescriptorTypeListCount = 1;
					MutableDescriptorTypeCreateInfo.pMutableDescriptorTypeLists = &MutableDescriptorTypeList;

					MutableDescriptorTypeCreateInfo.pNext = DescriptorSetLayoutCreateInfo.pNext;
					DescriptorSetLayoutCreateInfo.pNext = &MutableDescriptorTypeCreateInfo;
				}

				VkDescriptorSetLayout DescriptorSetLayout = VK_NULL_HANDLE;
				VERIFYVULKANRESULT(VulkanRHI::vkCreateDescriptorSetLayout(DeviceHandle, &DescriptorSetLayoutCreateInfo, VULKAN_CPU_ALLOCATOR, &DescriptorSetLayout));

				VkDeviceSize BindingOffset = 0;
				VulkanRHI::vkGetDescriptorSetLayoutBindingOffsetEXT(DeviceHandle, DescriptorSetLayout, 0u, &BindingOffset);
				check(BindingOffset == 0);

				VULKAN_SET_DEBUG_NAME(DeviceRef, VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, DescriptorSetLayout, TEXT("BindlessArray(%s)"), VK_TYPE_TO_STRING(VkDescriptorType, DescriptorSetLayoutBinding.descriptorType));

				return DescriptorSetLayout;
			}
		};

		// Create the descriptor buffer for a BindlessSetState
		auto CreateDescriptorBuffer = [&](BindlessSetState& InOutState, VkDescriptorBufferBindingInfoEXT& OutBufferBindingInfo)
		{
			// Skip unsupported descriptors
			if (InOutState.DescriptorTypes.Num() == 0)
			{
				return 0u;
			}

			ERHIDescriptorTypeMask TypeMask{};
			TArray<TStatId, TInlineAllocator<3>> AllocatorStats;

			AllocatorStats.Emplace(GET_STATID(STAT_VulkanBindlessDescriptorsAllocated));

			for (VkDescriptorType DescriptorType : InOutState.DescriptorTypes)
			{
				EnumAddFlags(TypeMask, GetUEDescriptorTypeMaskFromVkDescriptorType(DescriptorType));
				AllocatorStats.Emplace(GetStatForDescriptorType(DescriptorType));

				if (DescriptorType == VK_DESCRIPTOR_TYPE_SAMPLER)
				{
					AllocatorStats.Emplace(GET_STATID(STAT_BindlessSamplerDescriptorsAllocated));
				}
				else
				{
					AllocatorStats.Emplace(GET_STATID(STAT_BindlessResourceDescriptorsAllocated));
				}
			}

			InOutState.Allocator = new FRHIHeapDescriptorAllocator(TypeMask, InOutState.DescriptorCapacity, TConstArrayView<TStatId>(AllocatorStats));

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
			check(LayoutSizeInBytes == DescriptorBufferSize);

			if (IsSamplerSet)
			{
				checkf(DescriptorBufferSize < DescriptorBufferProperties.samplerDescriptorBufferAddressSpaceSize,
					TEXT("Sampler descriptor buffer size [%u] exceeded maximum [%llu]."),
					DescriptorBufferSize, DescriptorBufferProperties.samplerDescriptorBufferAddressSpaceSize);
			}

			// Create descriptor buffer
			{
				InOutState.BufferHandle = Device.CreateBuffer(DescriptorBufferSize, BufferUsageFlags);
			}

			// Allocate buffer memory, bind and map
			{
				VkMemoryRequirements BufferMemoryReqs;
				FMemory::Memzero(BufferMemoryReqs);
				VulkanRHI::vkGetBufferMemoryRequirements(DeviceHandle, InOutState.BufferHandle, &BufferMemoryReqs);
				check(BufferMemoryReqs.size >= DescriptorBufferSize);

				uint32 MemoryTypeIndex = 0;
				VERIFYVULKANRESULT(Device.GetDeviceMemoryManager().GetMemoryTypeFromProperties(BufferMemoryReqs.memoryTypeBits, GetDescriptorBufferMemoryType(Device), &MemoryTypeIndex));

				VkMemoryAllocateFlagsInfo FlagsInfo;
				ZeroVulkanStruct(FlagsInfo, VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO);
				FlagsInfo.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;

				VkMemoryAllocateInfo AllocateInfo;
				ZeroVulkanStruct(AllocateInfo, VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
				AllocateInfo.allocationSize = BufferMemoryReqs.size;
				AllocateInfo.memoryTypeIndex = MemoryTypeIndex;
				AllocateInfo.pNext = &FlagsInfo;

				VERIFYVULKANRESULT(VulkanRHI::vkAllocateMemory(DeviceHandle, &AllocateInfo, VULKAN_CPU_ALLOCATOR, &InOutState.MemoryHandle));
				VERIFYVULKANRESULT(VulkanRHI::vkBindBufferMemory(DeviceHandle, InOutState.BufferHandle, InOutState.MemoryHandle, 0));
				VERIFYVULKANRESULT(VulkanRHI::vkMapMemory(DeviceHandle, InOutState.MemoryHandle, 0, VK_WHOLE_SIZE, 0, (void**)&InOutState.MappedPointer));
				FMemory::Memzero(InOutState.MappedPointer, AllocateInfo.allocationSize);
			}

			// Setup the binding info
			{
				VkBufferDeviceAddressInfo AddressInfo;
				ZeroVulkanStruct(AddressInfo, VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO);
				AddressInfo.buffer = InOutState.BufferHandle;

				ZeroVulkanStruct(OutBufferBindingInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_BUFFER_BINDING_INFO_EXT);
				OutBufferBindingInfo.address = VulkanRHI::vkGetBufferDeviceAddressKHR(DeviceHandle, &AddressInfo);
				OutBufferBindingInfo.usage = BufferUsageFlags;
			}

			// Add the types to the global groups
			GRHIGlobals.DescriptorTypeGroups.Emplace(InOutState.Allocator->GetTypeMask());

			return IsSamplerSet ? 0u : DescriptorBufferSize;
		};

		// Fill in one state for each descriptor type
		uint32 TotalResourceDescriptorBufferSize = 0;
		for (uint32 SetIndex = 0; SetIndex < VulkanBindless::NumBindlessSets; ++SetIndex)
		{
			BindlessSetState& State = BindlessSetStates[SetIndex];
			State.DescriptorSetLayout = CreateDescriptorSetLayout(State);
			TotalResourceDescriptorBufferSize += CreateDescriptorBuffer(State, BufferBindingInfo[SetIndex]);
		}

		// Fill in the state for single-use UB
		// Uniform buffer descriptor set layout differ from the other resources, we reserve a fixed number of descriptors per stage for each draw/dispatch
		{
			// Guaranteed to be min 32 by Vulkan 1.4
			constexpr uint32 NumTotalBindings = VulkanBindless::MaxUniformBuffersTotal;

			TArray<VkDescriptorSetLayoutBinding> DescriptorSetLayoutBindings;
			DescriptorSetLayoutBindings.SetNumZeroed(NumTotalBindings);
			for (uint32 BindingIndex = 0; BindingIndex < NumTotalBindings; ++BindingIndex)
			{
				DescriptorSetLayoutBindings[BindingIndex].binding = BindingIndex;
				DescriptorSetLayoutBindings[BindingIndex].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
				DescriptorSetLayoutBindings[BindingIndex].descriptorCount = 1;
				DescriptorSetLayoutBindings[BindingIndex].stageFlags = VK_SHADER_STAGE_ALL;
			}

			VkDescriptorSetLayoutCreateInfo DescriptorSetLayoutCreateInfo;
			ZeroVulkanStruct(DescriptorSetLayoutCreateInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
			DescriptorSetLayoutCreateInfo.pBindings = DescriptorSetLayoutBindings.GetData();
			DescriptorSetLayoutCreateInfo.bindingCount = NumTotalBindings;
			DescriptorSetLayoutCreateInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
			DescriptorSetLayoutCreateInfo.pNext = nullptr;

			checkSlow(SingleUseUBDescriptorSetLayout == VK_NULL_HANDLE);
			VERIFYVULKANRESULT(VulkanRHI::vkCreateDescriptorSetLayout(DeviceHandle, &DescriptorSetLayoutCreateInfo, VULKAN_CPU_ALLOCATOR, &SingleUseUBDescriptorSetLayout));
			VULKAN_SET_DEBUG_NAME(Device, VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, SingleUseUBDescriptorSetLayout, TEXT("UBPushDescriptors(%d)"), NumTotalBindings);
		}

		checkf(TotalResourceDescriptorBufferSize < DescriptorBufferProperties.resourceDescriptorBufferAddressSpaceSize,
			TEXT("Combined resource descriptor buffer size of [%u] exceeded maximum [%llu]."),
			TotalResourceDescriptorBufferSize, DescriptorBufferProperties.resourceDescriptorBufferAddressSpaceSize);
	}

	// Now create the single pipeline layout used by everything
	{
		for (int32 LayoutIndex = 0; LayoutIndex < VulkanBindless::NumBindlessSets; ++LayoutIndex)
		{
			const BindlessSetState& State = BindlessSetStates[LayoutIndex];
			BindlessDescriptorSetLayouts[LayoutIndex] = State.DescriptorSetLayout;
		}
		BindlessDescriptorSetLayouts[VulkanBindless::BindlessSingleUseUniformBufferSet] = SingleUseUBDescriptorSetLayout;
		check(VulkanBindless::BindlessSingleUseUniformBufferSet < BindlessDescriptorSetLayouts.Num());

		VkPipelineLayoutCreateInfo PipelineLayoutCreateInfo;
		ZeroVulkanStruct(PipelineLayoutCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
		PipelineLayoutCreateInfo.setLayoutCount = BindlessDescriptorSetLayouts.Num();
		PipelineLayoutCreateInfo.pSetLayouts = BindlessDescriptorSetLayouts.GetData();
		PipelineLayoutCreateInfo.pushConstantRangeCount = UE_ARRAY_COUNT(PushConstantRanges);
		PipelineLayoutCreateInfo.pPushConstantRanges = PushConstantRanges;

		checkf((uint32)EPushConstantRangeType::Count == UE_ARRAY_COUNT(PushConstantRanges),
			TEXT("Mismatch between expected push constant range count (%d) and provided array size (%d)"), 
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
				VulkanRHI::vkDestroyDescriptorSetLayout(DeviceHandle, State.DescriptorSetLayout, VULKAN_CPU_ALLOCATOR);
				State.DescriptorSetLayout = VK_NULL_HANDLE;

				VulkanRHI::vkDestroyBuffer(DeviceHandle, State.BufferHandle, VULKAN_CPU_ALLOCATOR);
				State.BufferHandle = VK_NULL_HANDLE;

				VulkanRHI::vkUnmapMemory(DeviceHandle, State.MemoryHandle);
				VulkanRHI::vkFreeMemory(DeviceHandle, State.MemoryHandle, VULKAN_CPU_ALLOCATOR);
				State.MemoryHandle = VK_NULL_HANDLE;
			};

		for (uint32 SetIndex = 0; SetIndex < VulkanBindless::NumBindlessSets; ++SetIndex)
		{
			BindlessSetState& State = BindlessSetStates[SetIndex];
			if (!State.DescriptorTypes.IsEmpty())
			{
				DestroyBindlessState(State);
			}
		}

		VulkanRHI::vkDestroyDescriptorSetLayout(DeviceHandle, SingleUseUBDescriptorSetLayout, VULKAN_CPU_ALLOCATOR);
		SingleUseUBDescriptorSetLayout = VK_NULL_HANDLE;

		VulkanRHI::vkDestroyDescriptorSetLayout(DeviceHandle, EmptyDescriptorSetLayout, VULKAN_CPU_ALLOCATOR);
		EmptyDescriptorSetLayout = VK_NULL_HANDLE;
	}
}

void FVulkanBindlessDescriptorManager::BindDescriptorBuffers(VkCommandBuffer CommandBuffer, VkPipelineStageFlags SupportedStages)
{
	checkf(IsSupported(), TEXT("Trying to BindDescriptorBuffers but bindless is not supported!"));

	VulkanRHI::vkCmdBindDescriptorBuffersEXT(CommandBuffer, VulkanBindless::NumBindlessSets, BufferBindingInfo);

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

	VkPushDescriptorSetInfo PushDescriptorSetInfo =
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
		return GetBindlessState(DescriptorType).Allocator->Allocate(DescriptorType);
	}

	return FRHIDescriptorHandle();
}

TOptional<FRHIDescriptorAllocation> FVulkanBindlessDescriptorManager::AllocateDescriptors(ERHIDescriptorType DescriptorType, uint32 DescriptorCount)
{
	if (IsSupported())
	{
		return GetBindlessState(DescriptorType).Allocator->Allocate(DescriptorCount);
	}

	return TOptional<FRHIDescriptorAllocation>();
}


FRHIDescriptorHandle FVulkanBindlessDescriptorManager::AllocateDescriptor(ERHIDescriptorType DescriptorType, VkDeviceAddress BufferAddress, VkDeviceSize BufferSize)
{
	if (IsSupported())
	{
		FRHIDescriptorHandle DescriptorHandle = AllocateDescriptor(DescriptorType);
		UpdateDescriptor({}, DescriptorHandle, BufferAddress, BufferSize, true);
		return DescriptorHandle;
	}

	return FRHIDescriptorHandle();
}

FRHIDescriptorHandle FVulkanBindlessDescriptorManager::AllocateDescriptor(ERHIDescriptorType DescriptorType, FVulkanBuffer* Buffer, uint32 ExtraOffset)
{
	if (IsSupported())
	{
		FRHIDescriptorHandle DescriptorHandle = AllocateDescriptor(DescriptorType);
		UpdateDescriptor({}, DescriptorHandle, Buffer->GetHandle(), Buffer->GetOffset() + ExtraOffset, Buffer->GetCurrentSize() - ExtraOffset, true);
		return DescriptorHandle;
	}

	return FRHIDescriptorHandle();
}

FRHIDescriptorHandle FVulkanBindlessDescriptorManager::AllocateDescriptor(VkSampler VulkanSampler)
{
	if (IsSupported())
	{
		FRHIDescriptorHandle DescriptorHandle = AllocateDescriptor(ERHIDescriptorType::Sampler);
		UpdateDescriptor({}, DescriptorHandle, VulkanSampler);
		return DescriptorHandle;
	}

	return FRHIDescriptorHandle();
}

void FVulkanBindlessDescriptorManager::FreeDescriptor(FRHIDescriptorHandle DescriptorHandle)
{
	if (DescriptorHandle.IsValid())
	{
		BindlessSetState& State = GetBindlessState(DescriptorHandle.GetType());
		State.Allocator->Free(DescriptorHandle);

		const uint32 ByteOffset = DescriptorHandle.GetIndex() * State.DescriptorSize;
		FMemory::Memzero(&State.CPUDescriptorMemory[ByteOffset], State.DescriptorSize); // easier for debugging for now
	}
}

void FVulkanBindlessDescriptorManager::FreeDescriptors(FRHIDescriptorAllocation Allocation, VkDescriptorType DescriptorType)
{
	if (Allocation.Count > 0)
	{
		BindlessSetState& State = GetBindlessState(DescriptorType);
		State.Allocator->Free(Allocation);

		const uint32 ByteOffset = Allocation.StartIndex * State.DescriptorSize;
		FMemory::Memzero(&State.CPUDescriptorMemory[ByteOffset], State.DescriptorSize * Allocation.Count); // easier for debugging for now
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptorInternal(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkDescriptorDataEXT DescriptorData, bool bImmediateUpdate)
{
	checkf(DescriptorHandle.IsValid(), TEXT("Attemping to update invalid descriptor handle!"));

	const VkDescriptorType DescriptorType = GetVkDescriptorTypeFromUEDescriptorType(DescriptorHandle.GetType());

	BindlessSetState& State = GetBindlessState(DescriptorHandle.GetType());
	const uint32 ByteOffset = DescriptorHandle.GetIndex() * State.DescriptorSize;
	checkSlow(State.DescriptorTypes.Contains(DescriptorType));

	uint8* const CPUDescriptor = &State.CPUDescriptorMemory[ByteOffset];

	VkDescriptorGetInfoEXT Info;
	ZeroVulkanStruct(Info, VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT);
	Info.type = DescriptorType;
	Info.data = DescriptorData;
	VulkanRHI::vkGetDescriptorEXT(Device.GetHandle(), &Info, State.DescriptorSize, CPUDescriptor);

	if (bImmediateUpdate)
	{
		FMemory::Memcpy(&State.MappedPointer[ByteOffset], CPUDescriptor, State.DescriptorSize);
	}
	else
	{
		if (FVulkanCommandListContext * Context = Contexts[ERHIPipeline::Graphics])
		{
			FVulkanCommandBuffer* CmdBuffer = Context->GetActiveCmdBuffer();

			// :todo-jn:  Hack to avoid barriers/copies in renderpasses
			if (CmdBuffer->IsInsideRenderPass())
			{
				FMemory::Memcpy(&State.MappedPointer[ByteOffset], CPUDescriptor, State.DescriptorSize);
			}
			else
			{
				VulkanRHI::FStagingBuffer* StagingBuffer = Device.GetStagingManager().AcquireBuffer(State.DescriptorSize);
				FMemory::Memcpy(StagingBuffer->GetMappedPointer(), CPUDescriptor, State.DescriptorSize);

				VkMemoryBarrier2 MemoryBarrier;
				ZeroVulkanStruct(MemoryBarrier, VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
				MemoryBarrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
				MemoryBarrier.srcAccessMask = VK_ACCESS_2_DESCRIPTOR_BUFFER_READ_BIT_EXT | VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
				MemoryBarrier.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
				MemoryBarrier.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;

				VkDependencyInfo DependencyInfo;
				ZeroVulkanStruct(DependencyInfo, VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
				DependencyInfo.memoryBarrierCount = 1;
				DependencyInfo.pMemoryBarriers = &MemoryBarrier;
				VulkanRHI::vkCmdPipelineBarrier2KHR(CmdBuffer->GetHandle(), &DependencyInfo);

				VkBufferCopy Region = {};
				Region.srcOffset = 0;
				Region.dstOffset = ByteOffset;
				Region.size = State.DescriptorSize;
				VulkanRHI::vkCmdCopyBuffer(CmdBuffer->GetHandle(), StagingBuffer->GetHandle(), State.BufferHandle, 1, &Region);

				MemoryBarrier.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
				MemoryBarrier.srcAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
				MemoryBarrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
				MemoryBarrier.dstAccessMask = VK_ACCESS_2_DESCRIPTOR_BUFFER_READ_BIT_EXT;
				VulkanRHI::vkCmdPipelineBarrier2KHR(CmdBuffer->GetHandle(), &DependencyInfo);

				Device.GetStagingManager().ReleaseBuffer(Context, StagingBuffer);
			}
		}
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkSampler VulkanSampler)
{
	if (IsSupported())
	{
		VkDescriptorDataEXT DescriptorData;
		DescriptorData.pSampler = &VulkanSampler;
		UpdateDescriptorInternal(Contexts, DescriptorHandle, DescriptorData, true);
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkImageView ImageView, bool bIsDepthStencil, bool bImmediateUpdate)
{
	if (IsSupported())
	{
		check(DescriptorHandle.GetType() == ERHIDescriptorType::TextureSRV || DescriptorHandle.GetType() == ERHIDescriptorType::TextureUAV);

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
		check(DescriptorHandle.GetType() == ERHIDescriptorType::BufferSRV || DescriptorHandle.GetType() == ERHIDescriptorType::BufferUAV);

		VkBufferDeviceAddressInfo BufferInfo;
		ZeroVulkanStruct(BufferInfo, VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO);
		BufferInfo.buffer = VulkanBuffer;
		const VkDeviceAddress BufferAddress = VulkanRHI::vkGetBufferDeviceAddressKHR(Device.GetHandle(), &BufferInfo);

		UpdateDescriptor(Contexts, DescriptorHandle, BufferAddress + BufferOffset, BufferSize, bImmediateUpdate);
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkDeviceAddress BufferAddress, VkDeviceSize BufferSize, bool bImmediateUpdate)
{
	if (IsSupported())
	{
		check(DescriptorHandle.GetType() == ERHIDescriptorType::BufferSRV || DescriptorHandle.GetType() == ERHIDescriptorType::CBV || DescriptorHandle.GetType() == ERHIDescriptorType::BufferUAV);

		VkDescriptorAddressInfoEXT AddressInfo;
		ZeroVulkanStruct(AddressInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_ADDRESS_INFO_EXT);
		AddressInfo.address = BufferAddress;
		AddressInfo.range = BufferSize;

		VkDescriptorDataEXT DescriptorData;
		DescriptorData.pStorageBuffer = &AddressInfo;  // same pointer for uniform, it's a union
		UpdateDescriptorInternal(Contexts, DescriptorHandle, DescriptorData, bImmediateUpdate);
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, const VkBufferViewCreateInfo& ViewInfo, bool bImmediateUpdate)
{
	if (IsSupported())
	{
		check(DescriptorHandle.GetType() == ERHIDescriptorType::TypedBufferSRV || DescriptorHandle.GetType() == ERHIDescriptorType::TypedBufferUAV);

		// :todo-jn: start caching buffer addresses in resources to avoid the extra call
		VkBufferDeviceAddressInfo BufferInfo;
		ZeroVulkanStruct(BufferInfo, VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO);
		BufferInfo.buffer = ViewInfo.buffer;
		const VkDeviceAddress BufferAddress = VulkanRHI::vkGetBufferDeviceAddressKHR(Device.GetHandle(), &BufferInfo);

		VkDescriptorAddressInfoEXT AddressInfo;
		ZeroVulkanStruct(AddressInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_ADDRESS_INFO_EXT);
		AddressInfo.address = BufferAddress + ViewInfo.offset;
		AddressInfo.range = ViewInfo.range;
		AddressInfo.format = ViewInfo.format;

		VkDescriptorDataEXT DescriptorData;
		DescriptorData.pUniformTexelBuffer = &AddressInfo;  // same pointer for storage, it's a union
		UpdateDescriptorInternal(Contexts, DescriptorHandle, DescriptorData, bImmediateUpdate);
	}
}

void FVulkanBindlessDescriptorManager::UpdateDescriptor(const FVulkanContextArray& Contexts, FRHIDescriptorHandle DescriptorHandle, VkAccelerationStructureKHR AccelerationStructure, bool bImmediateUpdate)
{
	if (IsSupported())
	{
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
