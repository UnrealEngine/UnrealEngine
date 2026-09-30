// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// All platforms so platform extensions can build it, NessUObjectTests.Build.cs only adds the Ness modules where they're supported
[SupportedPlatforms(UnrealPlatformClass.All)]
public class NessUObjectTestsTarget : TestTargetRules
{
	public NessUObjectTestsTarget(TargetInfo Target) : base(Target)
	{
		// Collects all tests decorated with #if WITH_LOW_LEVELTESTS from dependencies
		bWithLowLevelTestsOverride = true;
		bCompileWithPluginSupport = true;

		// Unlike NessCoreTests, the NessUObject tests bind real CoreUObject types
		// (FName / FObjectImport / FObjectExport / FPackageFileSummary)
		bCompileAgainstCoreUObject = true;

		bBuildWithEditorOnlyData = Target.Platform.IsInGroup(UnrealPlatformGroup.Desktop)
			&& (Target.Configuration == UnrealTargetConfiguration.Debug || Target.Configuration == UnrealTargetConfiguration.Development);
	}
}
