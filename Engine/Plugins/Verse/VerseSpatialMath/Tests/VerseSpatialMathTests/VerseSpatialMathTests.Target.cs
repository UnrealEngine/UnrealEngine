// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class VerseSpatialMathTestsTarget : TestTargetRules
{
	public VerseSpatialMathTestsTarget(TargetInfo Target) : base(Target)
	{
		// VerseSpatialMath lives under Plugins/, so plugin support must be on for the dep to resolve.
		bCompileWithPluginSupport = true;
		bCompileAgainstCoreUObject = true;

		bBuildWithEditorOnlyData = Target.Platform.IsInGroup(UnrealPlatformGroup.Desktop)
			&& (Target.Configuration == UnrealTargetConfiguration.Debug || Target.Configuration == UnrealTargetConfiguration.DebugGame || Target.Configuration == UnrealTargetConfiguration.Development);
	}
}
