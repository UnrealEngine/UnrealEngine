// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// Modular worker meant for iteration during development.
[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class ShaderBuildWorkerTarget : ShaderBuildWorkerTargetBase
{
	public ShaderBuildWorkerTarget(TargetInfo Target) : base(Target)
	{
		BuildEnvironment = TargetBuildEnvironment.UniqueIfNeeded;
		SharedEnvironmentBaseTargetName = null;
		LinkType = TargetLinkType.Modular;

		bForceBuildShaderFormats = true;
	}
}
