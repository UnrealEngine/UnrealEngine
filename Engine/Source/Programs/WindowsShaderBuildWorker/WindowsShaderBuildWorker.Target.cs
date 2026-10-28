// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms("Win64")]
public class WindowsShaderBuildWorkerTarget : ShaderBuildWorkerTargetBase
{
	public WindowsShaderBuildWorkerTarget(TargetInfo Target) : base(Target)
	{
		ExtraModuleNames.Add("ShaderFormatD3D");
	}
}
