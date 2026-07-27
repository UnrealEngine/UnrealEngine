// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

// High-level entry points for (de)serializing whole Vulkan pipeline create-info graphs.
// This is the public surface most call sites use: derive an FVulkanArchiveContext (see
// VulkanArchiveContext.h), then call one of these to save/load an entire create-info chain
// through the generated per-struct operator<< in VulkanArchiveGen.h. The save/load direction
// is taken from the context.

#include "VulkanArchiveContext.h"
#include "VulkanArchiveGen.h"
#include "vulkan/vulkan.h"

namespace VulkanArchive
{
	// Serialize what is necessary to create a new device in a new process
	inline void SerializeDeviceCreateInfo(
		FVulkanArchiveContext& Ctx, 
		VkInstanceCreateInfo& InstanceCreateInfo,
		VkPhysicalDeviceProperties2& PhysicalDeviceProperties,
		VkDeviceCreateInfo& DeviceCreateInfo)
	{
		Ctx << InstanceCreateInfo;
		Ctx << PhysicalDeviceProperties;
		Ctx << DeviceCreateInfo;
	}
	
	// Serialize a VkGraphicsPipelineCreateInfo graph through Ctx (direction from Ctx).
	inline void SerializeGraphicsPipelineCreateInfo(
		FVulkanArchiveContext& Ctx, 
		const VkDescriptorSetLayoutCreateInfo*& DescriptorSetLayoutCreateInfos,
		VkPipelineLayoutCreateInfo& PipelineLayoutCreateInfo,
		const VkRenderPassCreateInfo*& RenderPassCreateInfo,
		const VkRenderPassCreateInfo2*& RenderPassCreateInfo2,
		VkGraphicsPipelineCreateInfo& GraphicsPipelineCreateInfo)
	{
		Ctx << PipelineLayoutCreateInfo;
		
		VulkanArchive::SerializeStructArray(Ctx, DescriptorSetLayoutCreateInfos, PipelineLayoutCreateInfo.setLayoutCount);

		VulkanArchive::SerializeOptional(Ctx, RenderPassCreateInfo);
		VulkanArchive::SerializeOptional(Ctx, RenderPassCreateInfo2);

		Ctx << GraphicsPipelineCreateInfo;
	}

	// Serialize a VkComputePipelineCreateInfo graph through Ctx (direction from Ctx).
	inline void SerializeComputePipelineCreateInfo(
		FVulkanArchiveContext& Ctx, 
		const VkDescriptorSetLayoutCreateInfo*& DescriptorSetLayoutCreateInfos,
		VkPipelineLayoutCreateInfo& PipelineLayoutCreateInfo,
		VkComputePipelineCreateInfo& ComputePipelineCreateInfo)
	{
		Ctx << PipelineLayoutCreateInfo;
		VulkanArchive::SerializeStructArray(Ctx, DescriptorSetLayoutCreateInfos, PipelineLayoutCreateInfo.setLayoutCount);
		Ctx << ComputePipelineCreateInfo;
	}
}
