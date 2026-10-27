// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class UbaCoordinatorHordeTestsTarget : TestTargetRules
{
	public UbaCoordinatorHordeTestsTarget(TargetInfo Target) : base(Target)
	{
		bCompileWithPluginSupport = false;
		bCompileAgainstCoreUObject = false;
	}
}
