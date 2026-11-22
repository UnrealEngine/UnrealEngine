// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class EngineLoopTestsTarget : TestTargetRules
{
	public EngineLoopTestsTarget(TargetInfo Target) : base(Target)
	{
		bCompileWithPluginSupport = false;
	}
}
