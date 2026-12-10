// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// All platforms so platform extensions can build it
[SupportedPlatforms(UnrealPlatformClass.All)]
public class NessCoreTestsTarget : TestTargetRules
{
	public NessCoreTestsTarget(TargetInfo Target) : base(Target)
	{
		// Collects all tests decorated with #if WITH_LOW_LEVELTESTS from dependencies
		bWithLowLevelTestsOverride = true;
		bCompileWithPluginSupport = true;
		bCompileAgainstCoreUObject = false;

		// Build tests with different permuations of FName case preserving and number outlining
		// BuildEnvironment = TargetBuildEnvironment.Unique;
		// bFNameOutlineNumber = true;
		// GlobalDefinitions.Add("WITH_CASE_PRESERVING_NAME=0");

		bBuildWithEditorOnlyData = Target.Platform.IsInGroup(UnrealPlatformGroup.Desktop)
			&& (Target.Configuration == UnrealTargetConfiguration.Debug || Target.Configuration == UnrealTargetConfiguration.DebugGame || Target.Configuration == UnrealTargetConfiguration.Development);
	}
}
