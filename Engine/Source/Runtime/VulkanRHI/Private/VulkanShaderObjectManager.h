// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VulkanPlatform.h"
#include "VulkanCommon.h"
#include "RHIResources.h"

class FVulkanDevice;
class FVulkanShader;
class FVulkanGraphicsPipelineState;


class FVulkanShaderObjectManager
{
public:
	FVulkanShaderObjectManager(FVulkanDevice& InDevice);

	void CreateShaderObject(FVulkanShader& VulkanShader);
	bool CreateLinkedShaderObjects(FVulkanGraphicsPipelineState* PSO, FVulkanShader* Shaders[ShaderStage::NumGraphicsStages], FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType PSOCompileType);

	void BindGraphicsShaderObjects(VkCommandBuffer CommandBufferHandle, TArrayView<FVulkanShader*> VulkanShaders);
	void BindComputeShaderObject(VkCommandBuffer CommandBufferHandle, FVulkanShader* VulkanShader);

private:
	VkShaderStageFlags GetPossibleNextStages(VkShaderStageFlagBits Stage);
	void InternalCreateShaderObject(FVulkanShader& VulkanShader);

	FVulkanDevice& Device;
};