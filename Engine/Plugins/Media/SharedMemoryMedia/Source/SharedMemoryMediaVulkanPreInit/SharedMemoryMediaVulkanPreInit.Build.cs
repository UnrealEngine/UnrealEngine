// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SharedMemoryMediaVulkanPreInit : ModuleRules
{
	public SharedMemoryMediaVulkanPreInit(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "RHI", "VulkanRHI" });
		AddEngineThirdPartyPrivateStaticDependencies(Target, "Vulkan");
	}
}
