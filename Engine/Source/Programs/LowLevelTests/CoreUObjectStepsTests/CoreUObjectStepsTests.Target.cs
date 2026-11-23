// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class CoreUObjectStepsTestsTarget : TestTargetRules
{
	public CoreUObjectStepsTestsTarget(TargetInfo Target) : base(Target)
	{
		bCompileWithPluginSupport = false;
		bCompileAgainstCoreUObject = true;
		bCompileAgainstApplicationCore = true;
	}
}
