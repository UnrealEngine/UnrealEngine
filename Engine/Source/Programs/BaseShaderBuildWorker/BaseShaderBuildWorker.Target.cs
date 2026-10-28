// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class BaseShaderBuildWorkerTarget : ShaderBuildWorkerTargetBase
{
	public BaseShaderBuildWorkerTarget(TargetInfo Target) : base(Target)
	{
		ExtraModuleNames.AddRange(new string[] { "ShaderFormatOpenGL", "ShaderFormatVectorVM", "VulkanShaderFormat" });
	}
}
