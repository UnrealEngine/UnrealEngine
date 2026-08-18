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
	~FVulkanShaderObjectManager();

	void CreateShaderObject(FVulkanShader& VulkanShader);
	void CreateLinkedShaderObjects(FVulkanGraphicsPipelineState& PSO, FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType PSOCompileType);

	bool ShouldLinkShaderObjects(FGraphicsPipelineStateInitializer::EPSOPrecacheCompileType PSOCompileType);

private:
	void InternalCreateShaderObject(FVulkanShader& VulkanShader);
	void CreateSpecializedShaderObjects(VkShaderCreateInfoEXT& InCreateInfo, FVulkanShader& Shader);

	FVulkanDevice& Device;

	FCriticalSection AsyncTaskLock;
	TSet<TRefCountPtr<FVulkanShader>> AsyncTasks;

	FCriticalSection LinkingTaskCS;
	FGraphEventRef LastLinkedShaderTask;
};
