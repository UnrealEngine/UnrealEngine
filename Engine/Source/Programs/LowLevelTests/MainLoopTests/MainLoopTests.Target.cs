// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class MainLoopTestsTarget : TestTargetRules
{
	public MainLoopTestsTarget(TargetInfo Target) : base(Target)
	{
		bCompileWithPluginSupport = false;
	}
}
