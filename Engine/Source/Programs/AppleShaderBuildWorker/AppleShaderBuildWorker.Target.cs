// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms("Win64", "Mac")]
public class AppleShaderBuildWorkerTarget : ShaderBuildWorkerTargetBase
{
	public AppleShaderBuildWorkerTarget(TargetInfo Target) : base(Target)
	{
		ExtraModuleNames.Add("MetalShaderFormat");
	}
}
