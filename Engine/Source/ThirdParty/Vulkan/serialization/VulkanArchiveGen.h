// *** GENERATED - DO NOT EDIT *** (GenerateVulkanArchive.py, VK_HEADER_VERSION 341)

#pragma once

#include "VulkanArchiveContext.h"
#include "vulkan/vulkan.h"
#include <stdio.h> // snprintf for LogError diagnostics

// --- Forward declarations (header-only: all definitions are inline below) ---
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkApplicationInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkAttachmentDescription& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkAttachmentDescription2& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkAttachmentDescriptionStencilLayout& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkAttachmentReference& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkAttachmentReference2& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkAttachmentReferenceStencilLayout& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkComputePipelineCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkConformanceVersion& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceConstantOffsetEXT& V);
inline void SerializeUnion(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceDataEXT& V, uint32_t Selector);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceHeapDataEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceIndirectAddressEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceIndirectIndexArrayEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceIndirectIndexEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourcePushIndexEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceShaderRecordIndexEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorSetAndBindingMappingEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorSetLayoutBinding& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorSetLayoutBindingFlagsCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorSetLayoutCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDeviceCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDeviceDiagnosticsConfigCreateInfoNV& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDevicePipelineBinaryInternalCacheControlKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDeviceQueueCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkExtent2D& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkFragmentShadingRateAttachmentInfoKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkGraphicsPipelineCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkGraphicsPipelineLibraryCreateInfoEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkInstanceCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkMutableDescriptorTypeCreateInfoEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkMutableDescriptorTypeListEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkOffset2D& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDevice16BitStorageFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceAccelerationStructureFeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceAddressBindingReportFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceBufferDeviceAddressFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDescriptorBufferFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDescriptorHeapFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDescriptorIndexingFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDeviceGeneratedCommandsFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDiagnosticsConfigFeaturesNV& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDynamicRenderingFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDynamicRenderingLocalReadFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDynamicRenderingUnusedAttachmentsFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceExtendedDynamicState2FeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceExtendedDynamicState3FeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceExtendedDynamicStateFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFaultFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFeatures2& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFragmentDensityMap2FeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFragmentDensityMapFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFragmentShadingRateFeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceHostImageCopyFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceHostQueryResetFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceImageCompressionControlFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceImageRobustnessFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceLimits& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMaintenance4Features& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMaintenance5Features& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMaintenance6Features& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMaintenance7FeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMaintenance9FeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMeshShaderFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMultiviewFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDevicePipelineBinaryFeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDevicePipelineCreationCacheControlFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDevicePresentId2FeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDevicePresentTimingFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceProperties& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceProperties2& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceRayQueryFeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceRayTracingLinearSweptSpheresFeaturesNV& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceRayTracingPipelineFeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceRayTracingValidationFeaturesNV& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceRobustness2FeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceSamplerYcbcrConversionFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceScalarBlockLayoutFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceSeparateDepthStencilLayoutsFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceShaderAtomicInt64Features& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceShaderFloat16Int8Features& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceShaderObjectFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceShaderUntypedPointersFeaturesKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceSparseProperties& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceSubgroupSizeControlFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceSynchronization2Features& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceTextureCompressionASTCHDRFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceTimelineSemaphoreFeatures& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan11Features& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan11Properties& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan12Features& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan12Properties& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan13Features& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan13Properties& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan14Features& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan14Properties& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineColorBlendAttachmentState& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineColorBlendStateCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineCreateFlags2CreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineDepthStencilStateCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineDynamicStateCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineFragmentShadingRateStateCreateInfoKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineInputAssemblyStateCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineLayoutCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineLibraryCreateInfoKHR& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineMultisampleStateCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineRasterizationStateCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineRenderingCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineRobustnessCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineShaderStageCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineShaderStageRequiredSubgroupSizeCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineTessellationStateCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineVertexInputStateCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineViewportStateCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPushConstantRange& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkRect2D& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkRenderPassCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkRenderPassCreateInfo2& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkRenderPassFragmentDensityMapCreateInfoEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkRenderingAttachmentLocationInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkRenderingInputAttachmentIndexInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSamplerCreateInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkShaderDescriptorSetAndBindingMappingInfoEXT& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSpecializationInfo& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSpecializationMapEntry& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkStencilOpState& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSubpassDependency& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSubpassDependency2& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSubpassDescription& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSubpassDescription2& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkVertexInputAttributeDescription& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkVertexInputBindingDescription& V);
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkViewport& V);

namespace VulkanArchive {

inline bool IsAllowedPNext(VkStructureType SType)
{
	switch (SType)
	{
	case VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR: return true;
	case VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO: return true;
	case VK_STRUCTURE_TYPE_FRAGMENT_SHADING_RATE_ATTACHMENT_INFO_KHR: return true;
	case VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_STENCIL_LAYOUT: return true;
	case VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_STENCIL_LAYOUT: return true;
	case VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_LOCATION_INFO: return true;
	case VK_STRUCTURE_TYPE_RENDERING_INPUT_ATTACHMENT_INDEX_INFO: return true;
	case VK_STRUCTURE_TYPE_PIPELINE_ROBUSTNESS_CREATE_INFO: return true;
	case VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO: return true;
	case VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO: return true;
	case VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT: return true;
	case VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR: return true;
	case VK_STRUCTURE_TYPE_RENDER_PASS_FRAGMENT_DENSITY_MAP_CREATE_INFO_EXT: return true;
	case VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO: return true;
	case VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT: return true;
	case VK_STRUCTURE_TYPE_SHADER_DESCRIPTOR_SET_AND_BINDING_MAPPING_INFO_EXT: return true;
	case VK_STRUCTURE_TYPE_DEVICE_DIAGNOSTICS_CONFIG_CREATE_INFO_NV: return true;
	case VK_STRUCTURE_TYPE_DEVICE_PIPELINE_BINARY_INTERNAL_CACHE_CONTROL_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ADDRESS_BINDING_REPORT_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_HEAP_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEVICE_GENERATED_COMMANDS_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DIAGNOSTICS_CONFIG_FEATURES_NV: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_LOCAL_READ_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_UNUSED_ATTACHMENTS_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_2_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_IMAGE_COPY_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_COMPRESSION_CONTROL_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_7_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_9_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_BINARY_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_LINEAR_SWEPT_SPHERES_FEATURES_NV: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_POSITION_FETCH_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_VALIDATION_FEATURES_NV: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SCALAR_BLOCK_LAYOUT_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SEPARATE_DEPTH_STENCIL_LAYOUTS_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_INT64_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_IMAGE_ATOMIC_INT64_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_OBJECT_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_UNTYPED_POINTERS_FEATURES_KHR: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXTURE_COMPRESSION_ASTC_HDR_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES: return true;
	case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_PROPERTIES: return true;
	default: return false;
	}
}

inline void SerializePNextChain(FVulkanArchiveContext& Ctx, const void*& pNext)
{
	if (Ctx.IsSaving())
	{
		// Advance to the first node we can serialize; unknown nodes are dropped, and each
		// drop is reported (the reconstructed chain will be missing that node).
		const VkBaseInStructure* Cur = (const VkBaseInStructure*)pNext;
		while (Cur && !IsAllowedPNext(Cur->sType))
		{
			char Msg[96];
			(void)snprintf(Msg, sizeof(Msg), "SerializePNextChain: dropped unrecognized pNext node (sType=%d)", (int)Cur->sType);
			Ctx.LogError(Msg);
			Cur = Cur->pNext;
		}
		uint32_t Tag = Cur ? (uint32_t)Cur->sType : 0u;
		Ctx.SerializePodValue(Tag);
		switch ((VkStructureType)Tag)
		{
		case VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR: { VkPipelineFragmentShadingRateStateCreateInfoKHR* Node = (VkPipelineFragmentShadingRateStateCreateInfoKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO: { VkPipelineShaderStageRequiredSubgroupSizeCreateInfo* Node = (VkPipelineShaderStageRequiredSubgroupSizeCreateInfo*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_FRAGMENT_SHADING_RATE_ATTACHMENT_INFO_KHR: { VkFragmentShadingRateAttachmentInfoKHR* Node = (VkFragmentShadingRateAttachmentInfoKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_STENCIL_LAYOUT: { VkAttachmentReferenceStencilLayout* Node = (VkAttachmentReferenceStencilLayout*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_STENCIL_LAYOUT: { VkAttachmentDescriptionStencilLayout* Node = (VkAttachmentDescriptionStencilLayout*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_LOCATION_INFO: { VkRenderingAttachmentLocationInfo* Node = (VkRenderingAttachmentLocationInfo*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_RENDERING_INPUT_ATTACHMENT_INDEX_INFO: { VkRenderingInputAttachmentIndexInfo* Node = (VkRenderingInputAttachmentIndexInfo*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PIPELINE_ROBUSTNESS_CREATE_INFO: { VkPipelineRobustnessCreateInfo* Node = (VkPipelineRobustnessCreateInfo*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO: { VkPipelineRenderingCreateInfo* Node = (VkPipelineRenderingCreateInfo*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO: { VkPipelineCreateFlags2CreateInfo* Node = (VkPipelineCreateFlags2CreateInfo*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT: { VkGraphicsPipelineLibraryCreateInfoEXT* Node = (VkGraphicsPipelineLibraryCreateInfoEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR: { VkPipelineLibraryCreateInfoKHR* Node = (VkPipelineLibraryCreateInfoKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_RENDER_PASS_FRAGMENT_DENSITY_MAP_CREATE_INFO_EXT: { VkRenderPassFragmentDensityMapCreateInfoEXT* Node = (VkRenderPassFragmentDensityMapCreateInfoEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO: { VkDescriptorSetLayoutBindingFlagsCreateInfo* Node = (VkDescriptorSetLayoutBindingFlagsCreateInfo*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT: { VkMutableDescriptorTypeCreateInfoEXT* Node = (VkMutableDescriptorTypeCreateInfoEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_SHADER_DESCRIPTOR_SET_AND_BINDING_MAPPING_INFO_EXT: { VkShaderDescriptorSetAndBindingMappingInfoEXT* Node = (VkShaderDescriptorSetAndBindingMappingInfoEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_DEVICE_DIAGNOSTICS_CONFIG_CREATE_INFO_NV: { VkDeviceDiagnosticsConfigCreateInfoNV* Node = (VkDeviceDiagnosticsConfigCreateInfoNV*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_DEVICE_PIPELINE_BINARY_INTERNAL_CACHE_CONTROL_KHR: { VkDevicePipelineBinaryInternalCacheControlKHR* Node = (VkDevicePipelineBinaryInternalCacheControlKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES: { VkPhysicalDevice16BitStorageFeatures* Node = (VkPhysicalDevice16BitStorageFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR: { VkPhysicalDeviceAccelerationStructureFeaturesKHR* Node = (VkPhysicalDeviceAccelerationStructureFeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ADDRESS_BINDING_REPORT_FEATURES_EXT: { VkPhysicalDeviceAddressBindingReportFeaturesEXT* Node = (VkPhysicalDeviceAddressBindingReportFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES: { VkPhysicalDeviceBufferDeviceAddressFeatures* Node = (VkPhysicalDeviceBufferDeviceAddressFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR: { VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR* Node = (VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT: { VkPhysicalDeviceDescriptorBufferFeaturesEXT* Node = (VkPhysicalDeviceDescriptorBufferFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_HEAP_FEATURES_EXT: { VkPhysicalDeviceDescriptorHeapFeaturesEXT* Node = (VkPhysicalDeviceDescriptorHeapFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES: { VkPhysicalDeviceDescriptorIndexingFeatures* Node = (VkPhysicalDeviceDescriptorIndexingFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEVICE_GENERATED_COMMANDS_FEATURES_EXT: { VkPhysicalDeviceDeviceGeneratedCommandsFeaturesEXT* Node = (VkPhysicalDeviceDeviceGeneratedCommandsFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DIAGNOSTICS_CONFIG_FEATURES_NV: { VkPhysicalDeviceDiagnosticsConfigFeaturesNV* Node = (VkPhysicalDeviceDiagnosticsConfigFeaturesNV*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES: { VkPhysicalDeviceDynamicRenderingFeatures* Node = (VkPhysicalDeviceDynamicRenderingFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_LOCAL_READ_FEATURES: { VkPhysicalDeviceDynamicRenderingLocalReadFeatures* Node = (VkPhysicalDeviceDynamicRenderingLocalReadFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_UNUSED_ATTACHMENTS_FEATURES_EXT: { VkPhysicalDeviceDynamicRenderingUnusedAttachmentsFeaturesEXT* Node = (VkPhysicalDeviceDynamicRenderingUnusedAttachmentsFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT: { VkPhysicalDeviceExtendedDynamicState2FeaturesEXT* Node = (VkPhysicalDeviceExtendedDynamicState2FeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT: { VkPhysicalDeviceExtendedDynamicState3FeaturesEXT* Node = (VkPhysicalDeviceExtendedDynamicState3FeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT: { VkPhysicalDeviceExtendedDynamicStateFeaturesEXT* Node = (VkPhysicalDeviceExtendedDynamicStateFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT: { VkPhysicalDeviceFaultFeaturesEXT* Node = (VkPhysicalDeviceFaultFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_2_FEATURES_EXT: { VkPhysicalDeviceFragmentDensityMap2FeaturesEXT* Node = (VkPhysicalDeviceFragmentDensityMap2FeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT: { VkPhysicalDeviceFragmentDensityMapFeaturesEXT* Node = (VkPhysicalDeviceFragmentDensityMapFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR: { VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR* Node = (VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT: { VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT* Node = (VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR: { VkPhysicalDeviceFragmentShadingRateFeaturesKHR* Node = (VkPhysicalDeviceFragmentShadingRateFeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT: { VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT* Node = (VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_IMAGE_COPY_FEATURES: { VkPhysicalDeviceHostImageCopyFeatures* Node = (VkPhysicalDeviceHostImageCopyFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES: { VkPhysicalDeviceHostQueryResetFeatures* Node = (VkPhysicalDeviceHostQueryResetFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_COMPRESSION_CONTROL_FEATURES_EXT: { VkPhysicalDeviceImageCompressionControlFeaturesEXT* Node = (VkPhysicalDeviceImageCompressionControlFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES: { VkPhysicalDeviceImageRobustnessFeatures* Node = (VkPhysicalDeviceImageRobustnessFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES: { VkPhysicalDeviceMaintenance4Features* Node = (VkPhysicalDeviceMaintenance4Features*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES: { VkPhysicalDeviceMaintenance5Features* Node = (VkPhysicalDeviceMaintenance5Features*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_FEATURES: { VkPhysicalDeviceMaintenance6Features* Node = (VkPhysicalDeviceMaintenance6Features*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_7_FEATURES_KHR: { VkPhysicalDeviceMaintenance7FeaturesKHR* Node = (VkPhysicalDeviceMaintenance7FeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_9_FEATURES_KHR: { VkPhysicalDeviceMaintenance9FeaturesKHR* Node = (VkPhysicalDeviceMaintenance9FeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT: { VkPhysicalDeviceMeshShaderFeaturesEXT* Node = (VkPhysicalDeviceMeshShaderFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES: { VkPhysicalDeviceMultiviewFeatures* Node = (VkPhysicalDeviceMultiviewFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_EXT: { VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT* Node = (VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_BINARY_FEATURES_KHR: { VkPhysicalDevicePipelineBinaryFeaturesKHR* Node = (VkPhysicalDevicePipelineBinaryFeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES: { VkPhysicalDevicePipelineCreationCacheControlFeatures* Node = (VkPhysicalDevicePipelineCreationCacheControlFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR: { VkPhysicalDevicePresentId2FeaturesKHR* Node = (VkPhysicalDevicePresentId2FeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT: { VkPhysicalDevicePresentTimingFeaturesEXT* Node = (VkPhysicalDevicePresentTimingFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR: { VkPhysicalDeviceRayQueryFeaturesKHR* Node = (VkPhysicalDeviceRayQueryFeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_LINEAR_SWEPT_SPHERES_FEATURES_NV: { VkPhysicalDeviceRayTracingLinearSweptSpheresFeaturesNV* Node = (VkPhysicalDeviceRayTracingLinearSweptSpheresFeaturesNV*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR: { VkPhysicalDeviceRayTracingPipelineFeaturesKHR* Node = (VkPhysicalDeviceRayTracingPipelineFeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_POSITION_FETCH_FEATURES_KHR: { VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR* Node = (VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_VALIDATION_FEATURES_NV: { VkPhysicalDeviceRayTracingValidationFeaturesNV* Node = (VkPhysicalDeviceRayTracingValidationFeaturesNV*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_KHR: { VkPhysicalDeviceRobustness2FeaturesKHR* Node = (VkPhysicalDeviceRobustness2FeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES: { VkPhysicalDeviceSamplerYcbcrConversionFeatures* Node = (VkPhysicalDeviceSamplerYcbcrConversionFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SCALAR_BLOCK_LAYOUT_FEATURES: { VkPhysicalDeviceScalarBlockLayoutFeatures* Node = (VkPhysicalDeviceScalarBlockLayoutFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SEPARATE_DEPTH_STENCIL_LAYOUTS_FEATURES: { VkPhysicalDeviceSeparateDepthStencilLayoutsFeatures* Node = (VkPhysicalDeviceSeparateDepthStencilLayoutsFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_INT64_FEATURES: { VkPhysicalDeviceShaderAtomicInt64Features* Node = (VkPhysicalDeviceShaderAtomicInt64Features*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES: { VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures* Node = (VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES: { VkPhysicalDeviceShaderFloat16Int8Features* Node = (VkPhysicalDeviceShaderFloat16Int8Features*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_IMAGE_ATOMIC_INT64_FEATURES_EXT: { VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT* Node = (VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_OBJECT_FEATURES_EXT: { VkPhysicalDeviceShaderObjectFeaturesEXT* Node = (VkPhysicalDeviceShaderObjectFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_UNTYPED_POINTERS_FEATURES_KHR: { VkPhysicalDeviceShaderUntypedPointersFeaturesKHR* Node = (VkPhysicalDeviceShaderUntypedPointersFeaturesKHR*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES: { VkPhysicalDeviceSubgroupSizeControlFeatures* Node = (VkPhysicalDeviceSubgroupSizeControlFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES: { VkPhysicalDeviceSynchronization2Features* Node = (VkPhysicalDeviceSynchronization2Features*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXTURE_COMPRESSION_ASTC_HDR_FEATURES: { VkPhysicalDeviceTextureCompressionASTCHDRFeatures* Node = (VkPhysicalDeviceTextureCompressionASTCHDRFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES: { VkPhysicalDeviceTimelineSemaphoreFeatures* Node = (VkPhysicalDeviceTimelineSemaphoreFeatures*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT: { VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT* Node = (VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2: { VkPhysicalDeviceFeatures2* Node = (VkPhysicalDeviceFeatures2*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES: { VkPhysicalDeviceVulkan11Features* Node = (VkPhysicalDeviceVulkan11Features*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES: { VkPhysicalDeviceVulkan12Features* Node = (VkPhysicalDeviceVulkan12Features*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES: { VkPhysicalDeviceVulkan13Features* Node = (VkPhysicalDeviceVulkan13Features*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES: { VkPhysicalDeviceVulkan14Features* Node = (VkPhysicalDeviceVulkan14Features*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES: { VkPhysicalDeviceVulkan11Properties* Node = (VkPhysicalDeviceVulkan11Properties*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES: { VkPhysicalDeviceVulkan12Properties* Node = (VkPhysicalDeviceVulkan12Properties*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES: { VkPhysicalDeviceVulkan13Properties* Node = (VkPhysicalDeviceVulkan13Properties*)Cur; Ctx << *Node; break; }
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_PROPERTIES: { VkPhysicalDeviceVulkan14Properties* Node = (VkPhysicalDeviceVulkan14Properties*)Cur; Ctx << *Node; break; }
		default: break; // Tag == 0: end of chain
		}
	}
	else
	{
		uint32_t Tag = 0;
		Ctx.SerializePodValue(Tag);
		pNext = nullptr;
		switch ((VkStructureType)Tag)
		{
		case VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR:
		{
			VkPipelineFragmentShadingRateStateCreateInfoKHR* Node = Ctx.Alloc<VkPipelineFragmentShadingRateStateCreateInfoKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO:
		{
			VkPipelineShaderStageRequiredSubgroupSizeCreateInfo* Node = Ctx.Alloc<VkPipelineShaderStageRequiredSubgroupSizeCreateInfo>();
			Node->sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_FRAGMENT_SHADING_RATE_ATTACHMENT_INFO_KHR:
		{
			VkFragmentShadingRateAttachmentInfoKHR* Node = Ctx.Alloc<VkFragmentShadingRateAttachmentInfoKHR>();
			Node->sType = VK_STRUCTURE_TYPE_FRAGMENT_SHADING_RATE_ATTACHMENT_INFO_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_STENCIL_LAYOUT:
		{
			VkAttachmentReferenceStencilLayout* Node = Ctx.Alloc<VkAttachmentReferenceStencilLayout>();
			Node->sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_STENCIL_LAYOUT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_STENCIL_LAYOUT:
		{
			VkAttachmentDescriptionStencilLayout* Node = Ctx.Alloc<VkAttachmentDescriptionStencilLayout>();
			Node->sType = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_STENCIL_LAYOUT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_LOCATION_INFO:
		{
			VkRenderingAttachmentLocationInfo* Node = Ctx.Alloc<VkRenderingAttachmentLocationInfo>();
			Node->sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_LOCATION_INFO;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_RENDERING_INPUT_ATTACHMENT_INDEX_INFO:
		{
			VkRenderingInputAttachmentIndexInfo* Node = Ctx.Alloc<VkRenderingInputAttachmentIndexInfo>();
			Node->sType = VK_STRUCTURE_TYPE_RENDERING_INPUT_ATTACHMENT_INDEX_INFO;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PIPELINE_ROBUSTNESS_CREATE_INFO:
		{
			VkPipelineRobustnessCreateInfo* Node = Ctx.Alloc<VkPipelineRobustnessCreateInfo>();
			Node->sType = VK_STRUCTURE_TYPE_PIPELINE_ROBUSTNESS_CREATE_INFO;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO:
		{
			VkPipelineRenderingCreateInfo* Node = Ctx.Alloc<VkPipelineRenderingCreateInfo>();
			Node->sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO:
		{
			VkPipelineCreateFlags2CreateInfo* Node = Ctx.Alloc<VkPipelineCreateFlags2CreateInfo>();
			Node->sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT:
		{
			VkGraphicsPipelineLibraryCreateInfoEXT* Node = Ctx.Alloc<VkGraphicsPipelineLibraryCreateInfoEXT>();
			Node->sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR:
		{
			VkPipelineLibraryCreateInfoKHR* Node = Ctx.Alloc<VkPipelineLibraryCreateInfoKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_RENDER_PASS_FRAGMENT_DENSITY_MAP_CREATE_INFO_EXT:
		{
			VkRenderPassFragmentDensityMapCreateInfoEXT* Node = Ctx.Alloc<VkRenderPassFragmentDensityMapCreateInfoEXT>();
			Node->sType = VK_STRUCTURE_TYPE_RENDER_PASS_FRAGMENT_DENSITY_MAP_CREATE_INFO_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO:
		{
			VkDescriptorSetLayoutBindingFlagsCreateInfo* Node = Ctx.Alloc<VkDescriptorSetLayoutBindingFlagsCreateInfo>();
			Node->sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT:
		{
			VkMutableDescriptorTypeCreateInfoEXT* Node = Ctx.Alloc<VkMutableDescriptorTypeCreateInfoEXT>();
			Node->sType = VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_SHADER_DESCRIPTOR_SET_AND_BINDING_MAPPING_INFO_EXT:
		{
			VkShaderDescriptorSetAndBindingMappingInfoEXT* Node = Ctx.Alloc<VkShaderDescriptorSetAndBindingMappingInfoEXT>();
			Node->sType = VK_STRUCTURE_TYPE_SHADER_DESCRIPTOR_SET_AND_BINDING_MAPPING_INFO_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_DEVICE_DIAGNOSTICS_CONFIG_CREATE_INFO_NV:
		{
			VkDeviceDiagnosticsConfigCreateInfoNV* Node = Ctx.Alloc<VkDeviceDiagnosticsConfigCreateInfoNV>();
			Node->sType = VK_STRUCTURE_TYPE_DEVICE_DIAGNOSTICS_CONFIG_CREATE_INFO_NV;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_DEVICE_PIPELINE_BINARY_INTERNAL_CACHE_CONTROL_KHR:
		{
			VkDevicePipelineBinaryInternalCacheControlKHR* Node = Ctx.Alloc<VkDevicePipelineBinaryInternalCacheControlKHR>();
			Node->sType = VK_STRUCTURE_TYPE_DEVICE_PIPELINE_BINARY_INTERNAL_CACHE_CONTROL_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES:
		{
			VkPhysicalDevice16BitStorageFeatures* Node = Ctx.Alloc<VkPhysicalDevice16BitStorageFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR:
		{
			VkPhysicalDeviceAccelerationStructureFeaturesKHR* Node = Ctx.Alloc<VkPhysicalDeviceAccelerationStructureFeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ADDRESS_BINDING_REPORT_FEATURES_EXT:
		{
			VkPhysicalDeviceAddressBindingReportFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceAddressBindingReportFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ADDRESS_BINDING_REPORT_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES:
		{
			VkPhysicalDeviceBufferDeviceAddressFeatures* Node = Ctx.Alloc<VkPhysicalDeviceBufferDeviceAddressFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR:
		{
			VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR* Node = Ctx.Alloc<VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT:
		{
			VkPhysicalDeviceDescriptorBufferFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceDescriptorBufferFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_HEAP_FEATURES_EXT:
		{
			VkPhysicalDeviceDescriptorHeapFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceDescriptorHeapFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_HEAP_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES:
		{
			VkPhysicalDeviceDescriptorIndexingFeatures* Node = Ctx.Alloc<VkPhysicalDeviceDescriptorIndexingFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEVICE_GENERATED_COMMANDS_FEATURES_EXT:
		{
			VkPhysicalDeviceDeviceGeneratedCommandsFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceDeviceGeneratedCommandsFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEVICE_GENERATED_COMMANDS_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DIAGNOSTICS_CONFIG_FEATURES_NV:
		{
			VkPhysicalDeviceDiagnosticsConfigFeaturesNV* Node = Ctx.Alloc<VkPhysicalDeviceDiagnosticsConfigFeaturesNV>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DIAGNOSTICS_CONFIG_FEATURES_NV;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES:
		{
			VkPhysicalDeviceDynamicRenderingFeatures* Node = Ctx.Alloc<VkPhysicalDeviceDynamicRenderingFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_LOCAL_READ_FEATURES:
		{
			VkPhysicalDeviceDynamicRenderingLocalReadFeatures* Node = Ctx.Alloc<VkPhysicalDeviceDynamicRenderingLocalReadFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_LOCAL_READ_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_UNUSED_ATTACHMENTS_FEATURES_EXT:
		{
			VkPhysicalDeviceDynamicRenderingUnusedAttachmentsFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceDynamicRenderingUnusedAttachmentsFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_UNUSED_ATTACHMENTS_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT:
		{
			VkPhysicalDeviceExtendedDynamicState2FeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceExtendedDynamicState2FeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT:
		{
			VkPhysicalDeviceExtendedDynamicState3FeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceExtendedDynamicState3FeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT:
		{
			VkPhysicalDeviceExtendedDynamicStateFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceExtendedDynamicStateFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT:
		{
			VkPhysicalDeviceFaultFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceFaultFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_2_FEATURES_EXT:
		{
			VkPhysicalDeviceFragmentDensityMap2FeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceFragmentDensityMap2FeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_2_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT:
		{
			VkPhysicalDeviceFragmentDensityMapFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceFragmentDensityMapFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR:
		{
			VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR* Node = Ctx.Alloc<VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT:
		{
			VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR:
		{
			VkPhysicalDeviceFragmentShadingRateFeaturesKHR* Node = Ctx.Alloc<VkPhysicalDeviceFragmentShadingRateFeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT:
		{
			VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_IMAGE_COPY_FEATURES:
		{
			VkPhysicalDeviceHostImageCopyFeatures* Node = Ctx.Alloc<VkPhysicalDeviceHostImageCopyFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_IMAGE_COPY_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES:
		{
			VkPhysicalDeviceHostQueryResetFeatures* Node = Ctx.Alloc<VkPhysicalDeviceHostQueryResetFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_COMPRESSION_CONTROL_FEATURES_EXT:
		{
			VkPhysicalDeviceImageCompressionControlFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceImageCompressionControlFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_COMPRESSION_CONTROL_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES:
		{
			VkPhysicalDeviceImageRobustnessFeatures* Node = Ctx.Alloc<VkPhysicalDeviceImageRobustnessFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES:
		{
			VkPhysicalDeviceMaintenance4Features* Node = Ctx.Alloc<VkPhysicalDeviceMaintenance4Features>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES:
		{
			VkPhysicalDeviceMaintenance5Features* Node = Ctx.Alloc<VkPhysicalDeviceMaintenance5Features>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_FEATURES:
		{
			VkPhysicalDeviceMaintenance6Features* Node = Ctx.Alloc<VkPhysicalDeviceMaintenance6Features>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_7_FEATURES_KHR:
		{
			VkPhysicalDeviceMaintenance7FeaturesKHR* Node = Ctx.Alloc<VkPhysicalDeviceMaintenance7FeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_7_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_9_FEATURES_KHR:
		{
			VkPhysicalDeviceMaintenance9FeaturesKHR* Node = Ctx.Alloc<VkPhysicalDeviceMaintenance9FeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_9_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT:
		{
			VkPhysicalDeviceMeshShaderFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceMeshShaderFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES:
		{
			VkPhysicalDeviceMultiviewFeatures* Node = Ctx.Alloc<VkPhysicalDeviceMultiviewFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_EXT:
		{
			VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_BINARY_FEATURES_KHR:
		{
			VkPhysicalDevicePipelineBinaryFeaturesKHR* Node = Ctx.Alloc<VkPhysicalDevicePipelineBinaryFeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_BINARY_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES:
		{
			VkPhysicalDevicePipelineCreationCacheControlFeatures* Node = Ctx.Alloc<VkPhysicalDevicePipelineCreationCacheControlFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR:
		{
			VkPhysicalDevicePresentId2FeaturesKHR* Node = Ctx.Alloc<VkPhysicalDevicePresentId2FeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT:
		{
			VkPhysicalDevicePresentTimingFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDevicePresentTimingFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR:
		{
			VkPhysicalDeviceRayQueryFeaturesKHR* Node = Ctx.Alloc<VkPhysicalDeviceRayQueryFeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_LINEAR_SWEPT_SPHERES_FEATURES_NV:
		{
			VkPhysicalDeviceRayTracingLinearSweptSpheresFeaturesNV* Node = Ctx.Alloc<VkPhysicalDeviceRayTracingLinearSweptSpheresFeaturesNV>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_LINEAR_SWEPT_SPHERES_FEATURES_NV;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR:
		{
			VkPhysicalDeviceRayTracingPipelineFeaturesKHR* Node = Ctx.Alloc<VkPhysicalDeviceRayTracingPipelineFeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_POSITION_FETCH_FEATURES_KHR:
		{
			VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR* Node = Ctx.Alloc<VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_POSITION_FETCH_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_VALIDATION_FEATURES_NV:
		{
			VkPhysicalDeviceRayTracingValidationFeaturesNV* Node = Ctx.Alloc<VkPhysicalDeviceRayTracingValidationFeaturesNV>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_VALIDATION_FEATURES_NV;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_KHR:
		{
			VkPhysicalDeviceRobustness2FeaturesKHR* Node = Ctx.Alloc<VkPhysicalDeviceRobustness2FeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES:
		{
			VkPhysicalDeviceSamplerYcbcrConversionFeatures* Node = Ctx.Alloc<VkPhysicalDeviceSamplerYcbcrConversionFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SCALAR_BLOCK_LAYOUT_FEATURES:
		{
			VkPhysicalDeviceScalarBlockLayoutFeatures* Node = Ctx.Alloc<VkPhysicalDeviceScalarBlockLayoutFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SCALAR_BLOCK_LAYOUT_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SEPARATE_DEPTH_STENCIL_LAYOUTS_FEATURES:
		{
			VkPhysicalDeviceSeparateDepthStencilLayoutsFeatures* Node = Ctx.Alloc<VkPhysicalDeviceSeparateDepthStencilLayoutsFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SEPARATE_DEPTH_STENCIL_LAYOUTS_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_INT64_FEATURES:
		{
			VkPhysicalDeviceShaderAtomicInt64Features* Node = Ctx.Alloc<VkPhysicalDeviceShaderAtomicInt64Features>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_INT64_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES:
		{
			VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures* Node = Ctx.Alloc<VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES:
		{
			VkPhysicalDeviceShaderFloat16Int8Features* Node = Ctx.Alloc<VkPhysicalDeviceShaderFloat16Int8Features>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_IMAGE_ATOMIC_INT64_FEATURES_EXT:
		{
			VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_IMAGE_ATOMIC_INT64_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_OBJECT_FEATURES_EXT:
		{
			VkPhysicalDeviceShaderObjectFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceShaderObjectFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_OBJECT_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_UNTYPED_POINTERS_FEATURES_KHR:
		{
			VkPhysicalDeviceShaderUntypedPointersFeaturesKHR* Node = Ctx.Alloc<VkPhysicalDeviceShaderUntypedPointersFeaturesKHR>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_UNTYPED_POINTERS_FEATURES_KHR;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES:
		{
			VkPhysicalDeviceSubgroupSizeControlFeatures* Node = Ctx.Alloc<VkPhysicalDeviceSubgroupSizeControlFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES:
		{
			VkPhysicalDeviceSynchronization2Features* Node = Ctx.Alloc<VkPhysicalDeviceSynchronization2Features>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXTURE_COMPRESSION_ASTC_HDR_FEATURES:
		{
			VkPhysicalDeviceTextureCompressionASTCHDRFeatures* Node = Ctx.Alloc<VkPhysicalDeviceTextureCompressionASTCHDRFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXTURE_COMPRESSION_ASTC_HDR_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES:
		{
			VkPhysicalDeviceTimelineSemaphoreFeatures* Node = Ctx.Alloc<VkPhysicalDeviceTimelineSemaphoreFeatures>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT:
		{
			VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT* Node = Ctx.Alloc<VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2:
		{
			VkPhysicalDeviceFeatures2* Node = Ctx.Alloc<VkPhysicalDeviceFeatures2>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES:
		{
			VkPhysicalDeviceVulkan11Features* Node = Ctx.Alloc<VkPhysicalDeviceVulkan11Features>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES:
		{
			VkPhysicalDeviceVulkan12Features* Node = Ctx.Alloc<VkPhysicalDeviceVulkan12Features>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES:
		{
			VkPhysicalDeviceVulkan13Features* Node = Ctx.Alloc<VkPhysicalDeviceVulkan13Features>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES:
		{
			VkPhysicalDeviceVulkan14Features* Node = Ctx.Alloc<VkPhysicalDeviceVulkan14Features>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES:
		{
			VkPhysicalDeviceVulkan11Properties* Node = Ctx.Alloc<VkPhysicalDeviceVulkan11Properties>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES:
		{
			VkPhysicalDeviceVulkan12Properties* Node = Ctx.Alloc<VkPhysicalDeviceVulkan12Properties>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES:
		{
			VkPhysicalDeviceVulkan13Properties* Node = Ctx.Alloc<VkPhysicalDeviceVulkan13Properties>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_PROPERTIES:
		{
			VkPhysicalDeviceVulkan14Properties* Node = Ctx.Alloc<VkPhysicalDeviceVulkan14Properties>();
			Node->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_PROPERTIES;
			Ctx << *Node;
			pNext = Node;
			break;
		}
		default:
			if (Tag != 0u)
			{
				// A non-zero tag we do not recognize: the stream was written by a different
				// allowlist (version mismatch) or is corrupt. The node body cannot be parsed,
				// so the stream is desynced from here on.
				char Msg[96];
				(void)snprintf(Msg, sizeof(Msg), "SerializePNextChain: unknown pNext tag %u in stream (corrupt or version-mismatched data)", Tag);
				Ctx.LogError(Msg);
			}
			break; // Tag == 0: end of chain
		}
	}
}

// Some chained structs (e.g. VkAttachmentReferenceStencilLayout) expose a non-const
// void* pNext; forward those to the const overload.
inline void SerializePNextChain(FVulkanArchiveContext& Ctx, void*& pNext)
{
	const void* Tmp = pNext;
	SerializePNextChain(Ctx, Tmp);
	pNext = const_cast<void*>(Tmp);
}

} // namespace VulkanArchive

// --- Definitions ---
inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkApplicationInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_APPLICATION_INFO) { Ctx.LogError("VkApplicationInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	VulkanArchive::SerializeString(Ctx, V.pApplicationName); // [string]
	Ctx.SerializePod(V.applicationVersion); // [pod]
	VulkanArchive::SerializeString(Ctx, V.pEngineName); // [string]
	Ctx.SerializePod(V.engineVersion); // [pod]
	Ctx.SerializePod(V.apiVersion); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkAttachmentDescription& V)
{
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.format); // [pod]
	Ctx.SerializePod(V.samples); // [pod]
	Ctx.SerializePod(V.loadOp); // [pod]
	Ctx.SerializePod(V.storeOp); // [pod]
	Ctx.SerializePod(V.stencilLoadOp); // [pod]
	Ctx.SerializePod(V.stencilStoreOp); // [pod]
	Ctx.SerializePod(V.initialLayout); // [pod]
	Ctx.SerializePod(V.finalLayout); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkAttachmentDescription2& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2) { Ctx.LogError("VkAttachmentDescription2: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.format); // [pod]
	Ctx.SerializePod(V.samples); // [pod]
	Ctx.SerializePod(V.loadOp); // [pod]
	Ctx.SerializePod(V.storeOp); // [pod]
	Ctx.SerializePod(V.stencilLoadOp); // [pod]
	Ctx.SerializePod(V.stencilStoreOp); // [pod]
	Ctx.SerializePod(V.initialLayout); // [pod]
	Ctx.SerializePod(V.finalLayout); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkAttachmentDescriptionStencilLayout& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_STENCIL_LAYOUT) { Ctx.LogError("VkAttachmentDescriptionStencilLayout: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.stencilInitialLayout); // [pod]
	Ctx.SerializePod(V.stencilFinalLayout); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkAttachmentReference& V)
{
	Ctx.SerializePod(V.attachment); // [pod]
	Ctx.SerializePod(V.layout); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkAttachmentReference2& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2) { Ctx.LogError("VkAttachmentReference2: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.attachment); // [pod]
	Ctx.SerializePod(V.layout); // [pod]
	Ctx.SerializePod(V.aspectMask); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkAttachmentReferenceStencilLayout& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_STENCIL_LAYOUT) { Ctx.LogError("VkAttachmentReferenceStencilLayout: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.stencilLayout); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkComputePipelineCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO) { Ctx.LogError("VkComputePipelineCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx << V.stage; // [struct value]
	if (Ctx.IsLoading()) { V.layout = VK_NULL_HANDLE; } // [handle skip]
	if (Ctx.IsLoading()) { V.basePipelineHandle = VK_NULL_HANDLE; } // [handle skip]
	Ctx.SerializePod(V.basePipelineIndex); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkConformanceVersion& V)
{
	Ctx.SerializePod(V.major); // [pod]
	Ctx.SerializePod(V.minor); // [pod]
	Ctx.SerializePod(V.subminor); // [pod]
	Ctx.SerializePod(V.patch); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceConstantOffsetEXT& V)
{
	Ctx.SerializePod(V.heapOffset); // [pod]
	Ctx.SerializePod(V.heapArrayStride); // [pod]
	VulkanArchive::SerializeOptional(Ctx, V.pEmbeddedSampler); // [opt struct]
	Ctx.SerializePod(V.samplerHeapOffset); // [pod]
	Ctx.SerializePod(V.samplerHeapArrayStride); // [pod]
	return Ctx;
}

inline void SerializeUnion(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceDataEXT& V, uint32_t Selector)
{
	switch (Selector)
	{
	case VK_DESCRIPTOR_MAPPING_SOURCE_HEAP_WITH_CONSTANT_OFFSET_EXT: Ctx << V.constantOffset; break; // [struct_value arm]
	case VK_DESCRIPTOR_MAPPING_SOURCE_HEAP_WITH_PUSH_INDEX_EXT: Ctx << V.pushIndex; break; // [struct_value arm]
	case VK_DESCRIPTOR_MAPPING_SOURCE_HEAP_WITH_INDIRECT_INDEX_EXT: Ctx << V.indirectIndex; break; // [struct_value arm]
	case VK_DESCRIPTOR_MAPPING_SOURCE_HEAP_WITH_INDIRECT_INDEX_ARRAY_EXT: Ctx << V.indirectIndexArray; break; // [struct_value arm]
	case VK_DESCRIPTOR_MAPPING_SOURCE_RESOURCE_HEAP_DATA_EXT: Ctx << V.heapData; break; // [struct_value arm]
	case VK_DESCRIPTOR_MAPPING_SOURCE_PUSH_DATA_EXT: Ctx.SerializePod(V.pushDataOffset); break; // [pod arm]
	case VK_DESCRIPTOR_MAPPING_SOURCE_PUSH_ADDRESS_EXT: Ctx.SerializePod(V.pushAddressOffset); break; // [pod arm]
	case VK_DESCRIPTOR_MAPPING_SOURCE_INDIRECT_ADDRESS_EXT: Ctx << V.indirectAddress; break; // [struct_value arm]
	case VK_DESCRIPTOR_MAPPING_SOURCE_HEAP_WITH_SHADER_RECORD_INDEX_EXT: Ctx << V.shaderRecordIndex; break; // [struct_value arm]
	case VK_DESCRIPTOR_MAPPING_SOURCE_SHADER_RECORD_DATA_EXT: Ctx.SerializePod(V.shaderRecordDataOffset); break; // [pod arm]
	case VK_DESCRIPTOR_MAPPING_SOURCE_SHADER_RECORD_ADDRESS_EXT: Ctx.SerializePod(V.shaderRecordAddressOffset); break; // [pod arm]
	default:
	{
		char Msg[128];
		(void)snprintf(Msg, sizeof(Msg), "VkDescriptorMappingSourceDataEXT: unknown selector value %u; union left unserialized", Selector);
		Ctx.LogError(Msg);
		break;
	}
	}
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceHeapDataEXT& V)
{
	Ctx.SerializePod(V.heapOffset); // [pod]
	Ctx.SerializePod(V.pushOffset); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceIndirectAddressEXT& V)
{
	Ctx.SerializePod(V.pushOffset); // [pod]
	Ctx.SerializePod(V.addressOffset); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceIndirectIndexArrayEXT& V)
{
	Ctx.SerializePod(V.heapOffset); // [pod]
	Ctx.SerializePod(V.pushOffset); // [pod]
	Ctx.SerializePod(V.addressOffset); // [pod]
	Ctx.SerializePod(V.heapIndexStride); // [pod]
	VulkanArchive::SerializeOptional(Ctx, V.pEmbeddedSampler); // [opt struct]
	Ctx.SerializePod(V.useCombinedImageSamplerIndex); // [pod]
	Ctx.SerializePod(V.samplerHeapOffset); // [pod]
	Ctx.SerializePod(V.samplerPushOffset); // [pod]
	Ctx.SerializePod(V.samplerAddressOffset); // [pod]
	Ctx.SerializePod(V.samplerHeapIndexStride); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceIndirectIndexEXT& V)
{
	Ctx.SerializePod(V.heapOffset); // [pod]
	Ctx.SerializePod(V.pushOffset); // [pod]
	Ctx.SerializePod(V.addressOffset); // [pod]
	Ctx.SerializePod(V.heapIndexStride); // [pod]
	Ctx.SerializePod(V.heapArrayStride); // [pod]
	VulkanArchive::SerializeOptional(Ctx, V.pEmbeddedSampler); // [opt struct]
	Ctx.SerializePod(V.useCombinedImageSamplerIndex); // [pod]
	Ctx.SerializePod(V.samplerHeapOffset); // [pod]
	Ctx.SerializePod(V.samplerPushOffset); // [pod]
	Ctx.SerializePod(V.samplerAddressOffset); // [pod]
	Ctx.SerializePod(V.samplerHeapIndexStride); // [pod]
	Ctx.SerializePod(V.samplerHeapArrayStride); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourcePushIndexEXT& V)
{
	Ctx.SerializePod(V.heapOffset); // [pod]
	Ctx.SerializePod(V.pushOffset); // [pod]
	Ctx.SerializePod(V.heapIndexStride); // [pod]
	Ctx.SerializePod(V.heapArrayStride); // [pod]
	VulkanArchive::SerializeOptional(Ctx, V.pEmbeddedSampler); // [opt struct]
	Ctx.SerializePod(V.useCombinedImageSamplerIndex); // [pod]
	Ctx.SerializePod(V.samplerHeapOffset); // [pod]
	Ctx.SerializePod(V.samplerPushOffset); // [pod]
	Ctx.SerializePod(V.samplerHeapIndexStride); // [pod]
	Ctx.SerializePod(V.samplerHeapArrayStride); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorMappingSourceShaderRecordIndexEXT& V)
{
	Ctx.SerializePod(V.heapOffset); // [pod]
	Ctx.SerializePod(V.shaderRecordOffset); // [pod]
	Ctx.SerializePod(V.heapIndexStride); // [pod]
	Ctx.SerializePod(V.heapArrayStride); // [pod]
	VulkanArchive::SerializeOptional(Ctx, V.pEmbeddedSampler); // [opt struct]
	Ctx.SerializePod(V.useCombinedImageSamplerIndex); // [pod]
	Ctx.SerializePod(V.samplerHeapOffset); // [pod]
	Ctx.SerializePod(V.samplerShaderRecordOffset); // [pod]
	Ctx.SerializePod(V.samplerHeapIndexStride); // [pod]
	Ctx.SerializePod(V.samplerHeapArrayStride); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorSetAndBindingMappingEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_DESCRIPTOR_SET_AND_BINDING_MAPPING_EXT) { Ctx.LogError("VkDescriptorSetAndBindingMappingEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.descriptorSet); // [pod]
	Ctx.SerializePod(V.firstBinding); // [pod]
	Ctx.SerializePod(V.bindingCount); // [pod]
	Ctx.SerializePod(V.resourceMask); // [pod]
	Ctx.SerializePod(V.source); // [pod]
	SerializeUnion(Ctx, V.sourceData, (uint32_t)V.source); // [selected union: discriminator=source]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorSetLayoutBinding& V)
{
	Ctx.SerializePod(V.binding); // [pod]
	Ctx.SerializePod(V.descriptorType); // [pod]
	Ctx.SerializePod(V.descriptorCount); // [pod]
	Ctx.SerializePod(V.stageFlags); // [pod]
	if (Ctx.IsLoading()) { V.pImmutableSamplers = nullptr; } // [handle array skip]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorSetLayoutBindingFlagsCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO) { Ctx.LogError("VkDescriptorSetLayoutBindingFlagsCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.bindingCount); // [pod]
	VulkanArchive::SerializePodArray(Ctx, V.pBindingFlags, V.bindingCount); // [pod array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDescriptorSetLayoutCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO) { Ctx.LogError("VkDescriptorSetLayoutCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.bindingCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pBindings, V.bindingCount); // [struct array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDeviceCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO) { Ctx.LogError("VkDeviceCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.queueCreateInfoCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pQueueCreateInfos, V.queueCreateInfoCount); // [struct array]
	Ctx.SerializePod(V.enabledLayerCount); // [pod]
	VulkanArchive::SerializeStringArray(Ctx, V.ppEnabledLayerNames, V.enabledLayerCount); // [string array]
	Ctx.SerializePod(V.enabledExtensionCount); // [pod]
	VulkanArchive::SerializeStringArray(Ctx, V.ppEnabledExtensionNames, V.enabledExtensionCount); // [string array]
	VulkanArchive::SerializeOptional(Ctx, V.pEnabledFeatures); // [opt struct]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDeviceDiagnosticsConfigCreateInfoNV& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_DEVICE_DIAGNOSTICS_CONFIG_CREATE_INFO_NV) { Ctx.LogError("VkDeviceDiagnosticsConfigCreateInfoNV: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDevicePipelineBinaryInternalCacheControlKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_DEVICE_PIPELINE_BINARY_INTERNAL_CACHE_CONTROL_KHR) { Ctx.LogError("VkDevicePipelineBinaryInternalCacheControlKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.disableInternalCache); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkDeviceQueueCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO) { Ctx.LogError("VkDeviceQueueCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.queueFamilyIndex); // [pod]
	Ctx.SerializePod(V.queueCount); // [pod]
	VulkanArchive::SerializePodArray(Ctx, V.pQueuePriorities, V.queueCount); // [pod array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkExtent2D& V)
{
	Ctx.SerializePod(V.width); // [pod]
	Ctx.SerializePod(V.height); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkFragmentShadingRateAttachmentInfoKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_FRAGMENT_SHADING_RATE_ATTACHMENT_INFO_KHR) { Ctx.LogError("VkFragmentShadingRateAttachmentInfoKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	VulkanArchive::SerializeOptional(Ctx, V.pFragmentShadingRateAttachment); // [opt struct]
	Ctx << V.shadingRateAttachmentTexelSize; // [struct value]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkGraphicsPipelineCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO) { Ctx.LogError("VkGraphicsPipelineCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.stageCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pStages, V.stageCount); // [struct array]
	VulkanArchive::SerializeOptional(Ctx, V.pVertexInputState); // [opt struct]
	VulkanArchive::SerializeOptional(Ctx, V.pInputAssemblyState); // [opt struct]
	VulkanArchive::SerializeOptional(Ctx, V.pTessellationState); // [opt struct]
	VulkanArchive::SerializeOptional(Ctx, V.pViewportState); // [opt struct]
	VulkanArchive::SerializeOptional(Ctx, V.pRasterizationState); // [opt struct]
	VulkanArchive::SerializeOptional(Ctx, V.pMultisampleState); // [opt struct]
	VulkanArchive::SerializeOptional(Ctx, V.pDepthStencilState); // [opt struct]
	VulkanArchive::SerializeOptional(Ctx, V.pColorBlendState); // [opt struct]
	VulkanArchive::SerializeOptional(Ctx, V.pDynamicState); // [opt struct]
	if (Ctx.IsLoading()) { V.layout = VK_NULL_HANDLE; } // [handle skip]
	if (Ctx.IsLoading()) { V.renderPass = VK_NULL_HANDLE; } // [handle skip]
	Ctx.SerializePod(V.subpass); // [pod]
	if (Ctx.IsLoading()) { V.basePipelineHandle = VK_NULL_HANDLE; } // [handle skip]
	Ctx.SerializePod(V.basePipelineIndex); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkGraphicsPipelineLibraryCreateInfoEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT) { Ctx.LogError("VkGraphicsPipelineLibraryCreateInfoEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkInstanceCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO) { Ctx.LogError("VkInstanceCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	VulkanArchive::SerializeOptional(Ctx, V.pApplicationInfo); // [opt struct]
	Ctx.SerializePod(V.enabledLayerCount); // [pod]
	VulkanArchive::SerializeStringArray(Ctx, V.ppEnabledLayerNames, V.enabledLayerCount); // [string array]
	Ctx.SerializePod(V.enabledExtensionCount); // [pod]
	VulkanArchive::SerializeStringArray(Ctx, V.ppEnabledExtensionNames, V.enabledExtensionCount); // [string array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkMutableDescriptorTypeCreateInfoEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT) { Ctx.LogError("VkMutableDescriptorTypeCreateInfoEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.mutableDescriptorTypeListCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pMutableDescriptorTypeLists, V.mutableDescriptorTypeListCount); // [struct array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkMutableDescriptorTypeListEXT& V)
{
	Ctx.SerializePod(V.descriptorTypeCount); // [pod]
	VulkanArchive::SerializePodArray(Ctx, V.pDescriptorTypes, V.descriptorTypeCount); // [pod array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkOffset2D& V)
{
	Ctx.SerializePod(V.x); // [pod]
	Ctx.SerializePod(V.y); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDevice16BitStorageFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES) { Ctx.LogError("VkPhysicalDevice16BitStorageFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.storageBuffer16BitAccess); // [pod]
	Ctx.SerializePod(V.uniformAndStorageBuffer16BitAccess); // [pod]
	Ctx.SerializePod(V.storagePushConstant16); // [pod]
	Ctx.SerializePod(V.storageInputOutput16); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceAccelerationStructureFeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR) { Ctx.LogError("VkPhysicalDeviceAccelerationStructureFeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.accelerationStructure); // [pod]
	Ctx.SerializePod(V.accelerationStructureCaptureReplay); // [pod]
	Ctx.SerializePod(V.accelerationStructureIndirectBuild); // [pod]
	Ctx.SerializePod(V.accelerationStructureHostCommands); // [pod]
	Ctx.SerializePod(V.descriptorBindingAccelerationStructureUpdateAfterBind); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceAddressBindingReportFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ADDRESS_BINDING_REPORT_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceAddressBindingReportFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.reportAddressBinding); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceBufferDeviceAddressFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES) { Ctx.LogError("VkPhysicalDeviceBufferDeviceAddressFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.bufferDeviceAddress); // [pod]
	Ctx.SerializePod(V.bufferDeviceAddressCaptureReplay); // [pod]
	Ctx.SerializePod(V.bufferDeviceAddressMultiDevice); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR) { Ctx.LogError("VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.computeDerivativeGroupQuads); // [pod]
	Ctx.SerializePod(V.computeDerivativeGroupLinear); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDescriptorBufferFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceDescriptorBufferFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.descriptorBuffer); // [pod]
	Ctx.SerializePod(V.descriptorBufferCaptureReplay); // [pod]
	Ctx.SerializePod(V.descriptorBufferImageLayoutIgnored); // [pod]
	Ctx.SerializePod(V.descriptorBufferPushDescriptors); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDescriptorHeapFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_HEAP_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceDescriptorHeapFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.descriptorHeap); // [pod]
	Ctx.SerializePod(V.descriptorHeapCaptureReplay); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDescriptorIndexingFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES) { Ctx.LogError("VkPhysicalDeviceDescriptorIndexingFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.shaderInputAttachmentArrayDynamicIndexing); // [pod]
	Ctx.SerializePod(V.shaderUniformTexelBufferArrayDynamicIndexing); // [pod]
	Ctx.SerializePod(V.shaderStorageTexelBufferArrayDynamicIndexing); // [pod]
	Ctx.SerializePod(V.shaderUniformBufferArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.shaderSampledImageArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.shaderStorageBufferArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.shaderStorageImageArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.shaderInputAttachmentArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.shaderUniformTexelBufferArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.shaderStorageTexelBufferArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.descriptorBindingUniformBufferUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.descriptorBindingSampledImageUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.descriptorBindingStorageImageUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.descriptorBindingStorageBufferUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.descriptorBindingUniformTexelBufferUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.descriptorBindingStorageTexelBufferUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.descriptorBindingUpdateUnusedWhilePending); // [pod]
	Ctx.SerializePod(V.descriptorBindingPartiallyBound); // [pod]
	Ctx.SerializePod(V.descriptorBindingVariableDescriptorCount); // [pod]
	Ctx.SerializePod(V.runtimeDescriptorArray); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDeviceGeneratedCommandsFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEVICE_GENERATED_COMMANDS_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceDeviceGeneratedCommandsFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.deviceGeneratedCommands); // [pod]
	Ctx.SerializePod(V.dynamicGeneratedPipelineLayout); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDiagnosticsConfigFeaturesNV& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DIAGNOSTICS_CONFIG_FEATURES_NV) { Ctx.LogError("VkPhysicalDeviceDiagnosticsConfigFeaturesNV: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.diagnosticsConfig); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDynamicRenderingFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES) { Ctx.LogError("VkPhysicalDeviceDynamicRenderingFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.dynamicRendering); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDynamicRenderingLocalReadFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_LOCAL_READ_FEATURES) { Ctx.LogError("VkPhysicalDeviceDynamicRenderingLocalReadFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.dynamicRenderingLocalRead); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceDynamicRenderingUnusedAttachmentsFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_UNUSED_ATTACHMENTS_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceDynamicRenderingUnusedAttachmentsFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.dynamicRenderingUnusedAttachments); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceExtendedDynamicState2FeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceExtendedDynamicState2FeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.extendedDynamicState2); // [pod]
	Ctx.SerializePod(V.extendedDynamicState2LogicOp); // [pod]
	Ctx.SerializePod(V.extendedDynamicState2PatchControlPoints); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceExtendedDynamicState3FeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceExtendedDynamicState3FeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.extendedDynamicState3TessellationDomainOrigin); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3DepthClampEnable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3PolygonMode); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3RasterizationSamples); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3SampleMask); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3AlphaToCoverageEnable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3AlphaToOneEnable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3LogicOpEnable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3ColorBlendEnable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3ColorBlendEquation); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3ColorWriteMask); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3RasterizationStream); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3ConservativeRasterizationMode); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3ExtraPrimitiveOverestimationSize); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3DepthClipEnable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3SampleLocationsEnable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3ColorBlendAdvanced); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3ProvokingVertexMode); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3LineRasterizationMode); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3LineStippleEnable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3DepthClipNegativeOneToOne); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3ViewportWScalingEnable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3ViewportSwizzle); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3CoverageToColorEnable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3CoverageToColorLocation); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3CoverageModulationMode); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3CoverageModulationTableEnable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3CoverageModulationTable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3CoverageReductionMode); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3RepresentativeFragmentTestEnable); // [pod]
	Ctx.SerializePod(V.extendedDynamicState3ShadingRateImageEnable); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceExtendedDynamicStateFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceExtendedDynamicStateFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.extendedDynamicState); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFaultFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceFaultFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.deviceFault); // [pod]
	Ctx.SerializePod(V.deviceFaultVendorBinary); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFeatures& V)
{
	Ctx.SerializePod(V.robustBufferAccess); // [pod]
	Ctx.SerializePod(V.fullDrawIndexUint32); // [pod]
	Ctx.SerializePod(V.imageCubeArray); // [pod]
	Ctx.SerializePod(V.independentBlend); // [pod]
	Ctx.SerializePod(V.geometryShader); // [pod]
	Ctx.SerializePod(V.tessellationShader); // [pod]
	Ctx.SerializePod(V.sampleRateShading); // [pod]
	Ctx.SerializePod(V.dualSrcBlend); // [pod]
	Ctx.SerializePod(V.logicOp); // [pod]
	Ctx.SerializePod(V.multiDrawIndirect); // [pod]
	Ctx.SerializePod(V.drawIndirectFirstInstance); // [pod]
	Ctx.SerializePod(V.depthClamp); // [pod]
	Ctx.SerializePod(V.depthBiasClamp); // [pod]
	Ctx.SerializePod(V.fillModeNonSolid); // [pod]
	Ctx.SerializePod(V.depthBounds); // [pod]
	Ctx.SerializePod(V.wideLines); // [pod]
	Ctx.SerializePod(V.largePoints); // [pod]
	Ctx.SerializePod(V.alphaToOne); // [pod]
	Ctx.SerializePod(V.multiViewport); // [pod]
	Ctx.SerializePod(V.samplerAnisotropy); // [pod]
	Ctx.SerializePod(V.textureCompressionETC2); // [pod]
	Ctx.SerializePod(V.textureCompressionASTC_LDR); // [pod]
	Ctx.SerializePod(V.textureCompressionBC); // [pod]
	Ctx.SerializePod(V.occlusionQueryPrecise); // [pod]
	Ctx.SerializePod(V.pipelineStatisticsQuery); // [pod]
	Ctx.SerializePod(V.vertexPipelineStoresAndAtomics); // [pod]
	Ctx.SerializePod(V.fragmentStoresAndAtomics); // [pod]
	Ctx.SerializePod(V.shaderTessellationAndGeometryPointSize); // [pod]
	Ctx.SerializePod(V.shaderImageGatherExtended); // [pod]
	Ctx.SerializePod(V.shaderStorageImageExtendedFormats); // [pod]
	Ctx.SerializePod(V.shaderStorageImageMultisample); // [pod]
	Ctx.SerializePod(V.shaderStorageImageReadWithoutFormat); // [pod]
	Ctx.SerializePod(V.shaderStorageImageWriteWithoutFormat); // [pod]
	Ctx.SerializePod(V.shaderUniformBufferArrayDynamicIndexing); // [pod]
	Ctx.SerializePod(V.shaderSampledImageArrayDynamicIndexing); // [pod]
	Ctx.SerializePod(V.shaderStorageBufferArrayDynamicIndexing); // [pod]
	Ctx.SerializePod(V.shaderStorageImageArrayDynamicIndexing); // [pod]
	Ctx.SerializePod(V.shaderClipDistance); // [pod]
	Ctx.SerializePod(V.shaderCullDistance); // [pod]
	Ctx.SerializePod(V.shaderFloat64); // [pod]
	Ctx.SerializePod(V.shaderInt64); // [pod]
	Ctx.SerializePod(V.shaderInt16); // [pod]
	Ctx.SerializePod(V.shaderResourceResidency); // [pod]
	Ctx.SerializePod(V.shaderResourceMinLod); // [pod]
	Ctx.SerializePod(V.sparseBinding); // [pod]
	Ctx.SerializePod(V.sparseResidencyBuffer); // [pod]
	Ctx.SerializePod(V.sparseResidencyImage2D); // [pod]
	Ctx.SerializePod(V.sparseResidencyImage3D); // [pod]
	Ctx.SerializePod(V.sparseResidency2Samples); // [pod]
	Ctx.SerializePod(V.sparseResidency4Samples); // [pod]
	Ctx.SerializePod(V.sparseResidency8Samples); // [pod]
	Ctx.SerializePod(V.sparseResidency16Samples); // [pod]
	Ctx.SerializePod(V.sparseResidencyAliased); // [pod]
	Ctx.SerializePod(V.variableMultisampleRate); // [pod]
	Ctx.SerializePod(V.inheritedQueries); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFeatures2& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) { Ctx.LogError("VkPhysicalDeviceFeatures2: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx << V.features; // [struct value]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFragmentDensityMap2FeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_2_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceFragmentDensityMap2FeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.fragmentDensityMapDeferred); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFragmentDensityMapFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceFragmentDensityMapFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.fragmentDensityMap); // [pod]
	Ctx.SerializePod(V.fragmentDensityMapDynamic); // [pod]
	Ctx.SerializePod(V.fragmentDensityMapNonSubsampledImages); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR) { Ctx.LogError("VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.fragmentShaderBarycentric); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.fragmentShaderSampleInterlock); // [pod]
	Ctx.SerializePod(V.fragmentShaderPixelInterlock); // [pod]
	Ctx.SerializePod(V.fragmentShaderShadingRateInterlock); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFragmentShadingRateFeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR) { Ctx.LogError("VkPhysicalDeviceFragmentShadingRateFeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.pipelineFragmentShadingRate); // [pod]
	Ctx.SerializePod(V.primitiveFragmentShadingRate); // [pod]
	Ctx.SerializePod(V.attachmentFragmentShadingRate); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.graphicsPipelineLibrary); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceHostImageCopyFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_IMAGE_COPY_FEATURES) { Ctx.LogError("VkPhysicalDeviceHostImageCopyFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.hostImageCopy); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceHostQueryResetFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES) { Ctx.LogError("VkPhysicalDeviceHostQueryResetFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.hostQueryReset); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceImageCompressionControlFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_COMPRESSION_CONTROL_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceImageCompressionControlFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.imageCompressionControl); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceImageRobustnessFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_ROBUSTNESS_FEATURES) { Ctx.LogError("VkPhysicalDeviceImageRobustnessFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.robustImageAccess); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceLimits& V)
{
	Ctx.SerializePod(V.maxImageDimension1D); // [pod]
	Ctx.SerializePod(V.maxImageDimension2D); // [pod]
	Ctx.SerializePod(V.maxImageDimension3D); // [pod]
	Ctx.SerializePod(V.maxImageDimensionCube); // [pod]
	Ctx.SerializePod(V.maxImageArrayLayers); // [pod]
	Ctx.SerializePod(V.maxTexelBufferElements); // [pod]
	Ctx.SerializePod(V.maxUniformBufferRange); // [pod]
	Ctx.SerializePod(V.maxStorageBufferRange); // [pod]
	Ctx.SerializePod(V.maxPushConstantsSize); // [pod]
	Ctx.SerializePod(V.maxMemoryAllocationCount); // [pod]
	Ctx.SerializePod(V.maxSamplerAllocationCount); // [pod]
	Ctx.SerializePod(V.bufferImageGranularity); // [pod]
	Ctx.SerializePod(V.sparseAddressSpaceSize); // [pod]
	Ctx.SerializePod(V.maxBoundDescriptorSets); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorSamplers); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorUniformBuffers); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorStorageBuffers); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorSampledImages); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorStorageImages); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorInputAttachments); // [pod]
	Ctx.SerializePod(V.maxPerStageResources); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetSamplers); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetUniformBuffers); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetUniformBuffersDynamic); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetStorageBuffers); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetStorageBuffersDynamic); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetSampledImages); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetStorageImages); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetInputAttachments); // [pod]
	Ctx.SerializePod(V.maxVertexInputAttributes); // [pod]
	Ctx.SerializePod(V.maxVertexInputBindings); // [pod]
	Ctx.SerializePod(V.maxVertexInputAttributeOffset); // [pod]
	Ctx.SerializePod(V.maxVertexInputBindingStride); // [pod]
	Ctx.SerializePod(V.maxVertexOutputComponents); // [pod]
	Ctx.SerializePod(V.maxTessellationGenerationLevel); // [pod]
	Ctx.SerializePod(V.maxTessellationPatchSize); // [pod]
	Ctx.SerializePod(V.maxTessellationControlPerVertexInputComponents); // [pod]
	Ctx.SerializePod(V.maxTessellationControlPerVertexOutputComponents); // [pod]
	Ctx.SerializePod(V.maxTessellationControlPerPatchOutputComponents); // [pod]
	Ctx.SerializePod(V.maxTessellationControlTotalOutputComponents); // [pod]
	Ctx.SerializePod(V.maxTessellationEvaluationInputComponents); // [pod]
	Ctx.SerializePod(V.maxTessellationEvaluationOutputComponents); // [pod]
	Ctx.SerializePod(V.maxGeometryShaderInvocations); // [pod]
	Ctx.SerializePod(V.maxGeometryInputComponents); // [pod]
	Ctx.SerializePod(V.maxGeometryOutputComponents); // [pod]
	Ctx.SerializePod(V.maxGeometryOutputVertices); // [pod]
	Ctx.SerializePod(V.maxGeometryTotalOutputComponents); // [pod]
	Ctx.SerializePod(V.maxFragmentInputComponents); // [pod]
	Ctx.SerializePod(V.maxFragmentOutputAttachments); // [pod]
	Ctx.SerializePod(V.maxFragmentDualSrcAttachments); // [pod]
	Ctx.SerializePod(V.maxFragmentCombinedOutputResources); // [pod]
	Ctx.SerializePod(V.maxComputeSharedMemorySize); // [pod]
	Ctx.SerializeBytes(&V.maxComputeWorkGroupCount[0], sizeof(V.maxComputeWorkGroupCount)); // [fixed pod]
	Ctx.SerializePod(V.maxComputeWorkGroupInvocations); // [pod]
	Ctx.SerializeBytes(&V.maxComputeWorkGroupSize[0], sizeof(V.maxComputeWorkGroupSize)); // [fixed pod]
	Ctx.SerializePod(V.subPixelPrecisionBits); // [pod]
	Ctx.SerializePod(V.subTexelPrecisionBits); // [pod]
	Ctx.SerializePod(V.mipmapPrecisionBits); // [pod]
	Ctx.SerializePod(V.maxDrawIndexedIndexValue); // [pod]
	Ctx.SerializePod(V.maxDrawIndirectCount); // [pod]
	Ctx.SerializePod(V.maxSamplerLodBias); // [pod]
	Ctx.SerializePod(V.maxSamplerAnisotropy); // [pod]
	Ctx.SerializePod(V.maxViewports); // [pod]
	Ctx.SerializeBytes(&V.maxViewportDimensions[0], sizeof(V.maxViewportDimensions)); // [fixed pod]
	Ctx.SerializeBytes(&V.viewportBoundsRange[0], sizeof(V.viewportBoundsRange)); // [fixed pod]
	Ctx.SerializePod(V.viewportSubPixelBits); // [pod]
	Ctx.SerializePod(V.minMemoryMapAlignment); // [pod]
	Ctx.SerializePod(V.minTexelBufferOffsetAlignment); // [pod]
	Ctx.SerializePod(V.minUniformBufferOffsetAlignment); // [pod]
	Ctx.SerializePod(V.minStorageBufferOffsetAlignment); // [pod]
	Ctx.SerializePod(V.minTexelOffset); // [pod]
	Ctx.SerializePod(V.maxTexelOffset); // [pod]
	Ctx.SerializePod(V.minTexelGatherOffset); // [pod]
	Ctx.SerializePod(V.maxTexelGatherOffset); // [pod]
	Ctx.SerializePod(V.minInterpolationOffset); // [pod]
	Ctx.SerializePod(V.maxInterpolationOffset); // [pod]
	Ctx.SerializePod(V.subPixelInterpolationOffsetBits); // [pod]
	Ctx.SerializePod(V.maxFramebufferWidth); // [pod]
	Ctx.SerializePod(V.maxFramebufferHeight); // [pod]
	Ctx.SerializePod(V.maxFramebufferLayers); // [pod]
	Ctx.SerializePod(V.framebufferColorSampleCounts); // [pod]
	Ctx.SerializePod(V.framebufferDepthSampleCounts); // [pod]
	Ctx.SerializePod(V.framebufferStencilSampleCounts); // [pod]
	Ctx.SerializePod(V.framebufferNoAttachmentsSampleCounts); // [pod]
	Ctx.SerializePod(V.maxColorAttachments); // [pod]
	Ctx.SerializePod(V.sampledImageColorSampleCounts); // [pod]
	Ctx.SerializePod(V.sampledImageIntegerSampleCounts); // [pod]
	Ctx.SerializePod(V.sampledImageDepthSampleCounts); // [pod]
	Ctx.SerializePod(V.sampledImageStencilSampleCounts); // [pod]
	Ctx.SerializePod(V.storageImageSampleCounts); // [pod]
	Ctx.SerializePod(V.maxSampleMaskWords); // [pod]
	Ctx.SerializePod(V.timestampComputeAndGraphics); // [pod]
	Ctx.SerializePod(V.timestampPeriod); // [pod]
	Ctx.SerializePod(V.maxClipDistances); // [pod]
	Ctx.SerializePod(V.maxCullDistances); // [pod]
	Ctx.SerializePod(V.maxCombinedClipAndCullDistances); // [pod]
	Ctx.SerializePod(V.discreteQueuePriorities); // [pod]
	Ctx.SerializeBytes(&V.pointSizeRange[0], sizeof(V.pointSizeRange)); // [fixed pod]
	Ctx.SerializeBytes(&V.lineWidthRange[0], sizeof(V.lineWidthRange)); // [fixed pod]
	Ctx.SerializePod(V.pointSizeGranularity); // [pod]
	Ctx.SerializePod(V.lineWidthGranularity); // [pod]
	Ctx.SerializePod(V.strictLines); // [pod]
	Ctx.SerializePod(V.standardSampleLocations); // [pod]
	Ctx.SerializePod(V.optimalBufferCopyOffsetAlignment); // [pod]
	Ctx.SerializePod(V.optimalBufferCopyRowPitchAlignment); // [pod]
	Ctx.SerializePod(V.nonCoherentAtomSize); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMaintenance4Features& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES) { Ctx.LogError("VkPhysicalDeviceMaintenance4Features: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.maintenance4); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMaintenance5Features& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES) { Ctx.LogError("VkPhysicalDeviceMaintenance5Features: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.maintenance5); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMaintenance6Features& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_FEATURES) { Ctx.LogError("VkPhysicalDeviceMaintenance6Features: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.maintenance6); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMaintenance7FeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_7_FEATURES_KHR) { Ctx.LogError("VkPhysicalDeviceMaintenance7FeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.maintenance7); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMaintenance9FeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_9_FEATURES_KHR) { Ctx.LogError("VkPhysicalDeviceMaintenance9FeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.maintenance9); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMeshShaderFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceMeshShaderFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.taskShader); // [pod]
	Ctx.SerializePod(V.meshShader); // [pod]
	Ctx.SerializePod(V.multiviewMeshShader); // [pod]
	Ctx.SerializePod(V.primitiveFragmentShadingRateMeshShader); // [pod]
	Ctx.SerializePod(V.meshShaderQueries); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMultiviewFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES) { Ctx.LogError("VkPhysicalDeviceMultiviewFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.multiview); // [pod]
	Ctx.SerializePod(V.multiviewGeometryShader); // [pod]
	Ctx.SerializePod(V.multiviewTessellationShader); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.mutableDescriptorType); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDevicePipelineBinaryFeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_BINARY_FEATURES_KHR) { Ctx.LogError("VkPhysicalDevicePipelineBinaryFeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.pipelineBinaries); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDevicePipelineCreationCacheControlFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES) { Ctx.LogError("VkPhysicalDevicePipelineCreationCacheControlFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.pipelineCreationCacheControl); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDevicePresentId2FeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR) { Ctx.LogError("VkPhysicalDevicePresentId2FeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.presentId2); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDevicePresentTimingFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT) { Ctx.LogError("VkPhysicalDevicePresentTimingFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.presentTiming); // [pod]
	Ctx.SerializePod(V.presentAtAbsoluteTime); // [pod]
	Ctx.SerializePod(V.presentAtRelativeTime); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceProperties& V)
{
	Ctx.SerializePod(V.apiVersion); // [pod]
	Ctx.SerializePod(V.driverVersion); // [pod]
	Ctx.SerializePod(V.vendorID); // [pod]
	Ctx.SerializePod(V.deviceID); // [pod]
	Ctx.SerializePod(V.deviceType); // [pod]
	Ctx.SerializeBytes(&V.deviceName[0], sizeof(V.deviceName)); // [fixed pod]
	Ctx.SerializeBytes(&V.pipelineCacheUUID[0], sizeof(V.pipelineCacheUUID)); // [fixed pod]
	Ctx << V.limits; // [struct value]
	Ctx << V.sparseProperties; // [struct value]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceProperties2& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2) { Ctx.LogError("VkPhysicalDeviceProperties2: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx << V.properties; // [struct value]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceRayQueryFeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR) { Ctx.LogError("VkPhysicalDeviceRayQueryFeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.rayQuery); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceRayTracingLinearSweptSpheresFeaturesNV& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_LINEAR_SWEPT_SPHERES_FEATURES_NV) { Ctx.LogError("VkPhysicalDeviceRayTracingLinearSweptSpheresFeaturesNV: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.spheres); // [pod]
	Ctx.SerializePod(V.linearSweptSpheres); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceRayTracingPipelineFeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR) { Ctx.LogError("VkPhysicalDeviceRayTracingPipelineFeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.rayTracingPipeline); // [pod]
	Ctx.SerializePod(V.rayTracingPipelineShaderGroupHandleCaptureReplay); // [pod]
	Ctx.SerializePod(V.rayTracingPipelineShaderGroupHandleCaptureReplayMixed); // [pod]
	Ctx.SerializePod(V.rayTracingPipelineTraceRaysIndirect); // [pod]
	Ctx.SerializePod(V.rayTraversalPrimitiveCulling); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_POSITION_FETCH_FEATURES_KHR) { Ctx.LogError("VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.rayTracingPositionFetch); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceRayTracingValidationFeaturesNV& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_VALIDATION_FEATURES_NV) { Ctx.LogError("VkPhysicalDeviceRayTracingValidationFeaturesNV: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.rayTracingValidation); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceRobustness2FeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_KHR) { Ctx.LogError("VkPhysicalDeviceRobustness2FeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.robustBufferAccess2); // [pod]
	Ctx.SerializePod(V.robustImageAccess2); // [pod]
	Ctx.SerializePod(V.nullDescriptor); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceSamplerYcbcrConversionFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES) { Ctx.LogError("VkPhysicalDeviceSamplerYcbcrConversionFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.samplerYcbcrConversion); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceScalarBlockLayoutFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SCALAR_BLOCK_LAYOUT_FEATURES) { Ctx.LogError("VkPhysicalDeviceScalarBlockLayoutFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.scalarBlockLayout); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceSeparateDepthStencilLayoutsFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SEPARATE_DEPTH_STENCIL_LAYOUTS_FEATURES) { Ctx.LogError("VkPhysicalDeviceSeparateDepthStencilLayoutsFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.separateDepthStencilLayouts); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceShaderAtomicInt64Features& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_INT64_FEATURES) { Ctx.LogError("VkPhysicalDeviceShaderAtomicInt64Features: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.shaderBufferInt64Atomics); // [pod]
	Ctx.SerializePod(V.shaderSharedInt64Atomics); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES) { Ctx.LogError("VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.shaderDemoteToHelperInvocation); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceShaderFloat16Int8Features& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES) { Ctx.LogError("VkPhysicalDeviceShaderFloat16Int8Features: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.shaderFloat16); // [pod]
	Ctx.SerializePod(V.shaderInt8); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_IMAGE_ATOMIC_INT64_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.shaderImageInt64Atomics); // [pod]
	Ctx.SerializePod(V.sparseImageInt64Atomics); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceShaderObjectFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_OBJECT_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceShaderObjectFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.shaderObject); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceShaderUntypedPointersFeaturesKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_UNTYPED_POINTERS_FEATURES_KHR) { Ctx.LogError("VkPhysicalDeviceShaderUntypedPointersFeaturesKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.shaderUntypedPointers); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceSparseProperties& V)
{
	Ctx.SerializePod(V.residencyStandard2DBlockShape); // [pod]
	Ctx.SerializePod(V.residencyStandard2DMultisampleBlockShape); // [pod]
	Ctx.SerializePod(V.residencyStandard3DBlockShape); // [pod]
	Ctx.SerializePod(V.residencyAlignedMipSize); // [pod]
	Ctx.SerializePod(V.residencyNonResidentStrict); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceSubgroupSizeControlFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES) { Ctx.LogError("VkPhysicalDeviceSubgroupSizeControlFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.subgroupSizeControl); // [pod]
	Ctx.SerializePod(V.computeFullSubgroups); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceSynchronization2Features& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES) { Ctx.LogError("VkPhysicalDeviceSynchronization2Features: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.synchronization2); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceTextureCompressionASTCHDRFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TEXTURE_COMPRESSION_ASTC_HDR_FEATURES) { Ctx.LogError("VkPhysicalDeviceTextureCompressionASTCHDRFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.textureCompressionASTC_HDR); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceTimelineSemaphoreFeatures& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES) { Ctx.LogError("VkPhysicalDeviceTimelineSemaphoreFeatures: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.timelineSemaphore); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT) { Ctx.LogError("VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.vertexInputDynamicState); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan11Features& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES) { Ctx.LogError("VkPhysicalDeviceVulkan11Features: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.storageBuffer16BitAccess); // [pod]
	Ctx.SerializePod(V.uniformAndStorageBuffer16BitAccess); // [pod]
	Ctx.SerializePod(V.storagePushConstant16); // [pod]
	Ctx.SerializePod(V.storageInputOutput16); // [pod]
	Ctx.SerializePod(V.multiview); // [pod]
	Ctx.SerializePod(V.multiviewGeometryShader); // [pod]
	Ctx.SerializePod(V.multiviewTessellationShader); // [pod]
	Ctx.SerializePod(V.variablePointersStorageBuffer); // [pod]
	Ctx.SerializePod(V.variablePointers); // [pod]
	Ctx.SerializePod(V.protectedMemory); // [pod]
	Ctx.SerializePod(V.samplerYcbcrConversion); // [pod]
	Ctx.SerializePod(V.shaderDrawParameters); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan11Properties& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES) { Ctx.LogError("VkPhysicalDeviceVulkan11Properties: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializeBytes(&V.deviceUUID[0], sizeof(V.deviceUUID)); // [fixed pod]
	Ctx.SerializeBytes(&V.driverUUID[0], sizeof(V.driverUUID)); // [fixed pod]
	Ctx.SerializeBytes(&V.deviceLUID[0], sizeof(V.deviceLUID)); // [fixed pod]
	Ctx.SerializePod(V.deviceNodeMask); // [pod]
	Ctx.SerializePod(V.deviceLUIDValid); // [pod]
	Ctx.SerializePod(V.subgroupSize); // [pod]
	Ctx.SerializePod(V.subgroupSupportedStages); // [pod]
	Ctx.SerializePod(V.subgroupSupportedOperations); // [pod]
	Ctx.SerializePod(V.subgroupQuadOperationsInAllStages); // [pod]
	Ctx.SerializePod(V.pointClippingBehavior); // [pod]
	Ctx.SerializePod(V.maxMultiviewViewCount); // [pod]
	Ctx.SerializePod(V.maxMultiviewInstanceIndex); // [pod]
	Ctx.SerializePod(V.protectedNoFault); // [pod]
	Ctx.SerializePod(V.maxPerSetDescriptors); // [pod]
	Ctx.SerializePod(V.maxMemoryAllocationSize); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan12Features& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES) { Ctx.LogError("VkPhysicalDeviceVulkan12Features: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.samplerMirrorClampToEdge); // [pod]
	Ctx.SerializePod(V.drawIndirectCount); // [pod]
	Ctx.SerializePod(V.storageBuffer8BitAccess); // [pod]
	Ctx.SerializePod(V.uniformAndStorageBuffer8BitAccess); // [pod]
	Ctx.SerializePod(V.storagePushConstant8); // [pod]
	Ctx.SerializePod(V.shaderBufferInt64Atomics); // [pod]
	Ctx.SerializePod(V.shaderSharedInt64Atomics); // [pod]
	Ctx.SerializePod(V.shaderFloat16); // [pod]
	Ctx.SerializePod(V.shaderInt8); // [pod]
	Ctx.SerializePod(V.descriptorIndexing); // [pod]
	Ctx.SerializePod(V.shaderInputAttachmentArrayDynamicIndexing); // [pod]
	Ctx.SerializePod(V.shaderUniformTexelBufferArrayDynamicIndexing); // [pod]
	Ctx.SerializePod(V.shaderStorageTexelBufferArrayDynamicIndexing); // [pod]
	Ctx.SerializePod(V.shaderUniformBufferArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.shaderSampledImageArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.shaderStorageBufferArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.shaderStorageImageArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.shaderInputAttachmentArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.shaderUniformTexelBufferArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.shaderStorageTexelBufferArrayNonUniformIndexing); // [pod]
	Ctx.SerializePod(V.descriptorBindingUniformBufferUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.descriptorBindingSampledImageUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.descriptorBindingStorageImageUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.descriptorBindingStorageBufferUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.descriptorBindingUniformTexelBufferUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.descriptorBindingStorageTexelBufferUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.descriptorBindingUpdateUnusedWhilePending); // [pod]
	Ctx.SerializePod(V.descriptorBindingPartiallyBound); // [pod]
	Ctx.SerializePod(V.descriptorBindingVariableDescriptorCount); // [pod]
	Ctx.SerializePod(V.runtimeDescriptorArray); // [pod]
	Ctx.SerializePod(V.samplerFilterMinmax); // [pod]
	Ctx.SerializePod(V.scalarBlockLayout); // [pod]
	Ctx.SerializePod(V.imagelessFramebuffer); // [pod]
	Ctx.SerializePod(V.uniformBufferStandardLayout); // [pod]
	Ctx.SerializePod(V.shaderSubgroupExtendedTypes); // [pod]
	Ctx.SerializePod(V.separateDepthStencilLayouts); // [pod]
	Ctx.SerializePod(V.hostQueryReset); // [pod]
	Ctx.SerializePod(V.timelineSemaphore); // [pod]
	Ctx.SerializePod(V.bufferDeviceAddress); // [pod]
	Ctx.SerializePod(V.bufferDeviceAddressCaptureReplay); // [pod]
	Ctx.SerializePod(V.bufferDeviceAddressMultiDevice); // [pod]
	Ctx.SerializePod(V.vulkanMemoryModel); // [pod]
	Ctx.SerializePod(V.vulkanMemoryModelDeviceScope); // [pod]
	Ctx.SerializePod(V.vulkanMemoryModelAvailabilityVisibilityChains); // [pod]
	Ctx.SerializePod(V.shaderOutputViewportIndex); // [pod]
	Ctx.SerializePod(V.shaderOutputLayer); // [pod]
	Ctx.SerializePod(V.subgroupBroadcastDynamicId); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan12Properties& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES) { Ctx.LogError("VkPhysicalDeviceVulkan12Properties: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.driverID); // [pod]
	Ctx.SerializeBytes(&V.driverName[0], sizeof(V.driverName)); // [fixed pod]
	Ctx.SerializeBytes(&V.driverInfo[0], sizeof(V.driverInfo)); // [fixed pod]
	Ctx << V.conformanceVersion; // [struct value]
	Ctx.SerializePod(V.denormBehaviorIndependence); // [pod]
	Ctx.SerializePod(V.roundingModeIndependence); // [pod]
	Ctx.SerializePod(V.shaderSignedZeroInfNanPreserveFloat16); // [pod]
	Ctx.SerializePod(V.shaderSignedZeroInfNanPreserveFloat32); // [pod]
	Ctx.SerializePod(V.shaderSignedZeroInfNanPreserveFloat64); // [pod]
	Ctx.SerializePod(V.shaderDenormPreserveFloat16); // [pod]
	Ctx.SerializePod(V.shaderDenormPreserveFloat32); // [pod]
	Ctx.SerializePod(V.shaderDenormPreserveFloat64); // [pod]
	Ctx.SerializePod(V.shaderDenormFlushToZeroFloat16); // [pod]
	Ctx.SerializePod(V.shaderDenormFlushToZeroFloat32); // [pod]
	Ctx.SerializePod(V.shaderDenormFlushToZeroFloat64); // [pod]
	Ctx.SerializePod(V.shaderRoundingModeRTEFloat16); // [pod]
	Ctx.SerializePod(V.shaderRoundingModeRTEFloat32); // [pod]
	Ctx.SerializePod(V.shaderRoundingModeRTEFloat64); // [pod]
	Ctx.SerializePod(V.shaderRoundingModeRTZFloat16); // [pod]
	Ctx.SerializePod(V.shaderRoundingModeRTZFloat32); // [pod]
	Ctx.SerializePod(V.shaderRoundingModeRTZFloat64); // [pod]
	Ctx.SerializePod(V.maxUpdateAfterBindDescriptorsInAllPools); // [pod]
	Ctx.SerializePod(V.shaderUniformBufferArrayNonUniformIndexingNative); // [pod]
	Ctx.SerializePod(V.shaderSampledImageArrayNonUniformIndexingNative); // [pod]
	Ctx.SerializePod(V.shaderStorageBufferArrayNonUniformIndexingNative); // [pod]
	Ctx.SerializePod(V.shaderStorageImageArrayNonUniformIndexingNative); // [pod]
	Ctx.SerializePod(V.shaderInputAttachmentArrayNonUniformIndexingNative); // [pod]
	Ctx.SerializePod(V.robustBufferAccessUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.quadDivergentImplicitLod); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorUpdateAfterBindSamplers); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorUpdateAfterBindUniformBuffers); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorUpdateAfterBindStorageBuffers); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorUpdateAfterBindSampledImages); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorUpdateAfterBindStorageImages); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorUpdateAfterBindInputAttachments); // [pod]
	Ctx.SerializePod(V.maxPerStageUpdateAfterBindResources); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetUpdateAfterBindSamplers); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetUpdateAfterBindUniformBuffers); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetUpdateAfterBindUniformBuffersDynamic); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetUpdateAfterBindStorageBuffers); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetUpdateAfterBindStorageBuffersDynamic); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetUpdateAfterBindSampledImages); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetUpdateAfterBindStorageImages); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetUpdateAfterBindInputAttachments); // [pod]
	Ctx.SerializePod(V.supportedDepthResolveModes); // [pod]
	Ctx.SerializePod(V.supportedStencilResolveModes); // [pod]
	Ctx.SerializePod(V.independentResolveNone); // [pod]
	Ctx.SerializePod(V.independentResolve); // [pod]
	Ctx.SerializePod(V.filterMinmaxSingleComponentFormats); // [pod]
	Ctx.SerializePod(V.filterMinmaxImageComponentMapping); // [pod]
	Ctx.SerializePod(V.maxTimelineSemaphoreValueDifference); // [pod]
	Ctx.SerializePod(V.framebufferIntegerColorSampleCounts); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan13Features& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES) { Ctx.LogError("VkPhysicalDeviceVulkan13Features: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.robustImageAccess); // [pod]
	Ctx.SerializePod(V.inlineUniformBlock); // [pod]
	Ctx.SerializePod(V.descriptorBindingInlineUniformBlockUpdateAfterBind); // [pod]
	Ctx.SerializePod(V.pipelineCreationCacheControl); // [pod]
	Ctx.SerializePod(V.privateData); // [pod]
	Ctx.SerializePod(V.shaderDemoteToHelperInvocation); // [pod]
	Ctx.SerializePod(V.shaderTerminateInvocation); // [pod]
	Ctx.SerializePod(V.subgroupSizeControl); // [pod]
	Ctx.SerializePod(V.computeFullSubgroups); // [pod]
	Ctx.SerializePod(V.synchronization2); // [pod]
	Ctx.SerializePod(V.textureCompressionASTC_HDR); // [pod]
	Ctx.SerializePod(V.shaderZeroInitializeWorkgroupMemory); // [pod]
	Ctx.SerializePod(V.dynamicRendering); // [pod]
	Ctx.SerializePod(V.shaderIntegerDotProduct); // [pod]
	Ctx.SerializePod(V.maintenance4); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan13Properties& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES) { Ctx.LogError("VkPhysicalDeviceVulkan13Properties: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.minSubgroupSize); // [pod]
	Ctx.SerializePod(V.maxSubgroupSize); // [pod]
	Ctx.SerializePod(V.maxComputeWorkgroupSubgroups); // [pod]
	Ctx.SerializePod(V.requiredSubgroupSizeStages); // [pod]
	Ctx.SerializePod(V.maxInlineUniformBlockSize); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorInlineUniformBlocks); // [pod]
	Ctx.SerializePod(V.maxPerStageDescriptorUpdateAfterBindInlineUniformBlocks); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetInlineUniformBlocks); // [pod]
	Ctx.SerializePod(V.maxDescriptorSetUpdateAfterBindInlineUniformBlocks); // [pod]
	Ctx.SerializePod(V.maxInlineUniformTotalSize); // [pod]
	Ctx.SerializePod(V.integerDotProduct8BitUnsignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct8BitSignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct8BitMixedSignednessAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct4x8BitPackedUnsignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct4x8BitPackedSignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct4x8BitPackedMixedSignednessAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct16BitUnsignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct16BitSignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct16BitMixedSignednessAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct32BitUnsignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct32BitSignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct32BitMixedSignednessAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct64BitUnsignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct64BitSignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProduct64BitMixedSignednessAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating8BitUnsignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating8BitSignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating8BitMixedSignednessAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating4x8BitPackedUnsignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating4x8BitPackedSignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating4x8BitPackedMixedSignednessAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating16BitUnsignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating16BitSignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating16BitMixedSignednessAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating32BitUnsignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating32BitSignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating32BitMixedSignednessAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating64BitUnsignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating64BitSignedAccelerated); // [pod]
	Ctx.SerializePod(V.integerDotProductAccumulatingSaturating64BitMixedSignednessAccelerated); // [pod]
	Ctx.SerializePod(V.storageTexelBufferOffsetAlignmentBytes); // [pod]
	Ctx.SerializePod(V.storageTexelBufferOffsetSingleTexelAlignment); // [pod]
	Ctx.SerializePod(V.uniformTexelBufferOffsetAlignmentBytes); // [pod]
	Ctx.SerializePod(V.uniformTexelBufferOffsetSingleTexelAlignment); // [pod]
	Ctx.SerializePod(V.maxBufferSize); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan14Features& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES) { Ctx.LogError("VkPhysicalDeviceVulkan14Features: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.globalPriorityQuery); // [pod]
	Ctx.SerializePod(V.shaderSubgroupRotate); // [pod]
	Ctx.SerializePod(V.shaderSubgroupRotateClustered); // [pod]
	Ctx.SerializePod(V.shaderFloatControls2); // [pod]
	Ctx.SerializePod(V.shaderExpectAssume); // [pod]
	Ctx.SerializePod(V.rectangularLines); // [pod]
	Ctx.SerializePod(V.bresenhamLines); // [pod]
	Ctx.SerializePod(V.smoothLines); // [pod]
	Ctx.SerializePod(V.stippledRectangularLines); // [pod]
	Ctx.SerializePod(V.stippledBresenhamLines); // [pod]
	Ctx.SerializePod(V.stippledSmoothLines); // [pod]
	Ctx.SerializePod(V.vertexAttributeInstanceRateDivisor); // [pod]
	Ctx.SerializePod(V.vertexAttributeInstanceRateZeroDivisor); // [pod]
	Ctx.SerializePod(V.indexTypeUint8); // [pod]
	Ctx.SerializePod(V.dynamicRenderingLocalRead); // [pod]
	Ctx.SerializePod(V.maintenance5); // [pod]
	Ctx.SerializePod(V.maintenance6); // [pod]
	Ctx.SerializePod(V.pipelineProtectedAccess); // [pod]
	Ctx.SerializePod(V.pipelineRobustness); // [pod]
	Ctx.SerializePod(V.hostImageCopy); // [pod]
	Ctx.SerializePod(V.pushDescriptor); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceVulkan14Properties& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_PROPERTIES) { Ctx.LogError("VkPhysicalDeviceVulkan14Properties: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.lineSubPixelPrecisionBits); // [pod]
	Ctx.SerializePod(V.maxVertexAttribDivisor); // [pod]
	Ctx.SerializePod(V.supportsNonZeroFirstInstance); // [pod]
	Ctx.SerializePod(V.maxPushDescriptors); // [pod]
	Ctx.SerializePod(V.dynamicRenderingLocalReadDepthStencilAttachments); // [pod]
	Ctx.SerializePod(V.dynamicRenderingLocalReadMultisampledAttachments); // [pod]
	Ctx.SerializePod(V.earlyFragmentMultisampleCoverageAfterSampleCounting); // [pod]
	Ctx.SerializePod(V.earlyFragmentSampleMaskTestBeforeSampleCounting); // [pod]
	Ctx.SerializePod(V.depthStencilSwizzleOneSupport); // [pod]
	Ctx.SerializePod(V.polygonModePointSize); // [pod]
	Ctx.SerializePod(V.nonStrictSinglePixelWideLinesUseParallelogram); // [pod]
	Ctx.SerializePod(V.nonStrictWideLinesUseParallelogram); // [pod]
	Ctx.SerializePod(V.blockTexelViewCompatibleMultipleLayers); // [pod]
	Ctx.SerializePod(V.maxCombinedImageSamplerDescriptorCount); // [pod]
	Ctx.SerializePod(V.fragmentShadingRateClampCombinerInputs); // [pod]
	Ctx.SerializePod(V.defaultRobustnessStorageBuffers); // [pod]
	Ctx.SerializePod(V.defaultRobustnessUniformBuffers); // [pod]
	Ctx.SerializePod(V.defaultRobustnessVertexInputs); // [pod]
	Ctx.SerializePod(V.defaultRobustnessImages); // [pod]
	Ctx.SerializePod(V.copySrcLayoutCount); // [pod]
	VulkanArchive::SerializePodArray(Ctx, const_cast<const VkImageLayout*&>(V.pCopySrcLayouts), V.copySrcLayoutCount); // [pod array]
	Ctx.SerializePod(V.copyDstLayoutCount); // [pod]
	VulkanArchive::SerializePodArray(Ctx, const_cast<const VkImageLayout*&>(V.pCopyDstLayouts), V.copyDstLayoutCount); // [pod array]
	Ctx.SerializeBytes(&V.optimalTilingLayoutUUID[0], sizeof(V.optimalTilingLayoutUUID)); // [fixed pod]
	Ctx.SerializePod(V.identicalMemoryTypeRequirements); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineColorBlendAttachmentState& V)
{
	Ctx.SerializePod(V.blendEnable); // [pod]
	Ctx.SerializePod(V.srcColorBlendFactor); // [pod]
	Ctx.SerializePod(V.dstColorBlendFactor); // [pod]
	Ctx.SerializePod(V.colorBlendOp); // [pod]
	Ctx.SerializePod(V.srcAlphaBlendFactor); // [pod]
	Ctx.SerializePod(V.dstAlphaBlendFactor); // [pod]
	Ctx.SerializePod(V.alphaBlendOp); // [pod]
	Ctx.SerializePod(V.colorWriteMask); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineColorBlendStateCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO) { Ctx.LogError("VkPipelineColorBlendStateCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.logicOpEnable); // [pod]
	Ctx.SerializePod(V.logicOp); // [pod]
	Ctx.SerializePod(V.attachmentCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pAttachments, V.attachmentCount); // [struct array]
	Ctx.SerializeBytes(&V.blendConstants[0], sizeof(V.blendConstants)); // [fixed pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineCreateFlags2CreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO) { Ctx.LogError("VkPipelineCreateFlags2CreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineDepthStencilStateCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO) { Ctx.LogError("VkPipelineDepthStencilStateCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.depthTestEnable); // [pod]
	Ctx.SerializePod(V.depthWriteEnable); // [pod]
	Ctx.SerializePod(V.depthCompareOp); // [pod]
	Ctx.SerializePod(V.depthBoundsTestEnable); // [pod]
	Ctx.SerializePod(V.stencilTestEnable); // [pod]
	Ctx << V.front; // [struct value]
	Ctx << V.back; // [struct value]
	Ctx.SerializePod(V.minDepthBounds); // [pod]
	Ctx.SerializePod(V.maxDepthBounds); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineDynamicStateCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO) { Ctx.LogError("VkPipelineDynamicStateCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.dynamicStateCount); // [pod]
	VulkanArchive::SerializePodArray(Ctx, V.pDynamicStates, V.dynamicStateCount); // [pod array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineFragmentShadingRateStateCreateInfoKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR) { Ctx.LogError("VkPipelineFragmentShadingRateStateCreateInfoKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx << V.fragmentSize; // [struct value]
	Ctx.SerializeBytes(&V.combinerOps[0], sizeof(V.combinerOps)); // [fixed pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineInputAssemblyStateCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO) { Ctx.LogError("VkPipelineInputAssemblyStateCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.topology); // [pod]
	Ctx.SerializePod(V.primitiveRestartEnable); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineLayoutCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO) { Ctx.LogError("VkPipelineLayoutCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.setLayoutCount); // [pod]
	if (Ctx.IsLoading()) { V.pSetLayouts = nullptr; } // [handle array skip]
	Ctx.SerializePod(V.pushConstantRangeCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pPushConstantRanges, V.pushConstantRangeCount); // [struct array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineLibraryCreateInfoKHR& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR) { Ctx.LogError("VkPipelineLibraryCreateInfoKHR: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.libraryCount); // [pod]
	if (Ctx.IsLoading()) { V.pLibraries = nullptr; } // [handle array skip]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineMultisampleStateCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO) { Ctx.LogError("VkPipelineMultisampleStateCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.rasterizationSamples); // [pod]
	Ctx.SerializePod(V.sampleShadingEnable); // [pod]
	Ctx.SerializePod(V.minSampleShading); // [pod]
	VulkanArchive::SerializeSkippedArray(Ctx, V.pSampleMask, "VkPipelineMultisampleStateCreateInfo.pSampleMask: non-null value dropped on save (member is never serialized)"); // [skip_array: non-evaluable len]
	Ctx.SerializePod(V.alphaToCoverageEnable); // [pod]
	Ctx.SerializePod(V.alphaToOneEnable); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineRasterizationStateCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO) { Ctx.LogError("VkPipelineRasterizationStateCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.depthClampEnable); // [pod]
	Ctx.SerializePod(V.rasterizerDiscardEnable); // [pod]
	Ctx.SerializePod(V.polygonMode); // [pod]
	Ctx.SerializePod(V.cullMode); // [pod]
	Ctx.SerializePod(V.frontFace); // [pod]
	Ctx.SerializePod(V.depthBiasEnable); // [pod]
	Ctx.SerializePod(V.depthBiasConstantFactor); // [pod]
	Ctx.SerializePod(V.depthBiasClamp); // [pod]
	Ctx.SerializePod(V.depthBiasSlopeFactor); // [pod]
	Ctx.SerializePod(V.lineWidth); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineRenderingCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO) { Ctx.LogError("VkPipelineRenderingCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.viewMask); // [pod]
	Ctx.SerializePod(V.colorAttachmentCount); // [pod]
	VulkanArchive::SerializePodArray(Ctx, V.pColorAttachmentFormats, V.colorAttachmentCount); // [pod array]
	Ctx.SerializePod(V.depthAttachmentFormat); // [pod]
	Ctx.SerializePod(V.stencilAttachmentFormat); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineRobustnessCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_ROBUSTNESS_CREATE_INFO) { Ctx.LogError("VkPipelineRobustnessCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.storageBuffers); // [pod]
	Ctx.SerializePod(V.uniformBuffers); // [pod]
	Ctx.SerializePod(V.vertexInputs); // [pod]
	Ctx.SerializePod(V.images); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineShaderStageCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO) { Ctx.LogError("VkPipelineShaderStageCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.stage); // [pod]
	if (Ctx.IsLoading()) { V.module = VK_NULL_HANDLE; } // [handle skip]
	VulkanArchive::SerializeString(Ctx, V.pName); // [string]
	VulkanArchive::SerializeOptional(Ctx, V.pSpecializationInfo); // [opt struct]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineShaderStageRequiredSubgroupSizeCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO) { Ctx.LogError("VkPipelineShaderStageRequiredSubgroupSizeCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.requiredSubgroupSize); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineTessellationStateCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO) { Ctx.LogError("VkPipelineTessellationStateCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.patchControlPoints); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineVertexInputStateCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO) { Ctx.LogError("VkPipelineVertexInputStateCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.vertexBindingDescriptionCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pVertexBindingDescriptions, V.vertexBindingDescriptionCount); // [struct array]
	Ctx.SerializePod(V.vertexAttributeDescriptionCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pVertexAttributeDescriptions, V.vertexAttributeDescriptionCount); // [struct array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPipelineViewportStateCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO) { Ctx.LogError("VkPipelineViewportStateCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.viewportCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pViewports, V.viewportCount); // [struct array]
	Ctx.SerializePod(V.scissorCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pScissors, V.scissorCount); // [struct array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkPushConstantRange& V)
{
	Ctx.SerializePod(V.stageFlags); // [pod]
	Ctx.SerializePod(V.offset); // [pod]
	Ctx.SerializePod(V.size); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkRect2D& V)
{
	Ctx << V.offset; // [struct value]
	Ctx << V.extent; // [struct value]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkRenderPassCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO) { Ctx.LogError("VkRenderPassCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.attachmentCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pAttachments, V.attachmentCount); // [struct array]
	Ctx.SerializePod(V.subpassCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pSubpasses, V.subpassCount); // [struct array]
	Ctx.SerializePod(V.dependencyCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pDependencies, V.dependencyCount); // [struct array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkRenderPassCreateInfo2& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2) { Ctx.LogError("VkRenderPassCreateInfo2: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.attachmentCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pAttachments, V.attachmentCount); // [struct array]
	Ctx.SerializePod(V.subpassCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pSubpasses, V.subpassCount); // [struct array]
	Ctx.SerializePod(V.dependencyCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pDependencies, V.dependencyCount); // [struct array]
	Ctx.SerializePod(V.correlatedViewMaskCount); // [pod]
	VulkanArchive::SerializePodArray(Ctx, V.pCorrelatedViewMasks, V.correlatedViewMaskCount); // [pod array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkRenderPassFragmentDensityMapCreateInfoEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_RENDER_PASS_FRAGMENT_DENSITY_MAP_CREATE_INFO_EXT) { Ctx.LogError("VkRenderPassFragmentDensityMapCreateInfoEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx << V.fragmentDensityMapAttachment; // [struct value]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkRenderingAttachmentLocationInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_LOCATION_INFO) { Ctx.LogError("VkRenderingAttachmentLocationInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.colorAttachmentCount); // [pod]
	VulkanArchive::SerializePodArray(Ctx, V.pColorAttachmentLocations, V.colorAttachmentCount); // [pod array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkRenderingInputAttachmentIndexInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_RENDERING_INPUT_ATTACHMENT_INDEX_INFO) { Ctx.LogError("VkRenderingInputAttachmentIndexInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.colorAttachmentCount); // [pod]
	VulkanArchive::SerializePodArray(Ctx, V.pColorAttachmentInputIndices, V.colorAttachmentCount); // [pod array]
	VulkanArchive::SerializeOptionalPod(Ctx, V.pDepthInputAttachmentIndex); // [opt pod]
	VulkanArchive::SerializeOptionalPod(Ctx, V.pStencilInputAttachmentIndex); // [opt pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSamplerCreateInfo& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO) { Ctx.LogError("VkSamplerCreateInfo: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.magFilter); // [pod]
	Ctx.SerializePod(V.minFilter); // [pod]
	Ctx.SerializePod(V.mipmapMode); // [pod]
	Ctx.SerializePod(V.addressModeU); // [pod]
	Ctx.SerializePod(V.addressModeV); // [pod]
	Ctx.SerializePod(V.addressModeW); // [pod]
	Ctx.SerializePod(V.mipLodBias); // [pod]
	Ctx.SerializePod(V.anisotropyEnable); // [pod]
	Ctx.SerializePod(V.maxAnisotropy); // [pod]
	Ctx.SerializePod(V.compareEnable); // [pod]
	Ctx.SerializePod(V.compareOp); // [pod]
	Ctx.SerializePod(V.minLod); // [pod]
	Ctx.SerializePod(V.maxLod); // [pod]
	Ctx.SerializePod(V.borderColor); // [pod]
	Ctx.SerializePod(V.unnormalizedCoordinates); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkShaderDescriptorSetAndBindingMappingInfoEXT& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_SHADER_DESCRIPTOR_SET_AND_BINDING_MAPPING_INFO_EXT) { Ctx.LogError("VkShaderDescriptorSetAndBindingMappingInfoEXT: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.mappingCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pMappings, V.mappingCount); // [struct array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSpecializationInfo& V)
{
	Ctx.SerializePod(V.mapEntryCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pMapEntries, V.mapEntryCount); // [struct array]
	Ctx.SerializePod(V.dataSize); // [pod]
	VulkanArchive::SerializeBlob(Ctx, V.pData, V.dataSize); // [blob]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSpecializationMapEntry& V)
{
	Ctx.SerializePod(V.constantID); // [pod]
	Ctx.SerializePod(V.offset); // [pod]
	Ctx.SerializePod(V.size); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkStencilOpState& V)
{
	Ctx.SerializePod(V.failOp); // [pod]
	Ctx.SerializePod(V.passOp); // [pod]
	Ctx.SerializePod(V.depthFailOp); // [pod]
	Ctx.SerializePod(V.compareOp); // [pod]
	Ctx.SerializePod(V.compareMask); // [pod]
	Ctx.SerializePod(V.writeMask); // [pod]
	Ctx.SerializePod(V.reference); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSubpassDependency& V)
{
	Ctx.SerializePod(V.srcSubpass); // [pod]
	Ctx.SerializePod(V.dstSubpass); // [pod]
	Ctx.SerializePod(V.srcStageMask); // [pod]
	Ctx.SerializePod(V.dstStageMask); // [pod]
	Ctx.SerializePod(V.srcAccessMask); // [pod]
	Ctx.SerializePod(V.dstAccessMask); // [pod]
	Ctx.SerializePod(V.dependencyFlags); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSubpassDependency2& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_SUBPASS_DEPENDENCY_2) { Ctx.LogError("VkSubpassDependency2: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.srcSubpass); // [pod]
	Ctx.SerializePod(V.dstSubpass); // [pod]
	Ctx.SerializePod(V.srcStageMask); // [pod]
	Ctx.SerializePod(V.dstStageMask); // [pod]
	Ctx.SerializePod(V.srcAccessMask); // [pod]
	Ctx.SerializePod(V.dstAccessMask); // [pod]
	Ctx.SerializePod(V.dependencyFlags); // [pod]
	Ctx.SerializePod(V.viewOffset); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSubpassDescription& V)
{
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.pipelineBindPoint); // [pod]
	Ctx.SerializePod(V.inputAttachmentCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pInputAttachments, V.inputAttachmentCount); // [struct array]
	Ctx.SerializePod(V.colorAttachmentCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pColorAttachments, V.colorAttachmentCount); // [struct array]
	VulkanArchive::SerializeStructArray(Ctx, V.pResolveAttachments, V.colorAttachmentCount); // [struct array]
	VulkanArchive::SerializeOptional(Ctx, V.pDepthStencilAttachment); // [opt struct]
	Ctx.SerializePod(V.preserveAttachmentCount); // [pod]
	VulkanArchive::SerializePodArray(Ctx, V.pPreserveAttachments, V.preserveAttachmentCount); // [pod array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSubpassDescription2& V)
{
	Ctx.SerializePod(V.sType); // [stype]
	if (V.sType != VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2) { Ctx.LogError("VkSubpassDescription2: unexpected sType (unset by caller on save, or corrupt/desynced stream on load)"); }
	VulkanArchive::SerializePNextChain(Ctx, V.pNext); // [pnext]
	Ctx.SerializePod(V.flags); // [pod]
	Ctx.SerializePod(V.pipelineBindPoint); // [pod]
	Ctx.SerializePod(V.viewMask); // [pod]
	Ctx.SerializePod(V.inputAttachmentCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pInputAttachments, V.inputAttachmentCount); // [struct array]
	Ctx.SerializePod(V.colorAttachmentCount); // [pod]
	VulkanArchive::SerializeStructArray(Ctx, V.pColorAttachments, V.colorAttachmentCount); // [struct array]
	VulkanArchive::SerializeStructArray(Ctx, V.pResolveAttachments, V.colorAttachmentCount); // [struct array]
	VulkanArchive::SerializeOptional(Ctx, V.pDepthStencilAttachment); // [opt struct]
	Ctx.SerializePod(V.preserveAttachmentCount); // [pod]
	VulkanArchive::SerializePodArray(Ctx, V.pPreserveAttachments, V.preserveAttachmentCount); // [pod array]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkVertexInputAttributeDescription& V)
{
	Ctx.SerializePod(V.location); // [pod]
	Ctx.SerializePod(V.binding); // [pod]
	Ctx.SerializePod(V.format); // [pod]
	Ctx.SerializePod(V.offset); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkVertexInputBindingDescription& V)
{
	Ctx.SerializePod(V.binding); // [pod]
	Ctx.SerializePod(V.stride); // [pod]
	Ctx.SerializePod(V.inputRate); // [pod]
	return Ctx;
}

inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkViewport& V)
{
	Ctx.SerializePod(V.x); // [pod]
	Ctx.SerializePod(V.y); // [pod]
	Ctx.SerializePod(V.width); // [pod]
	Ctx.SerializePod(V.height); // [pod]
	Ctx.SerializePod(V.minDepth); // [pod]
	Ctx.SerializePod(V.maxDepth); // [pod]
	return Ctx;
}
