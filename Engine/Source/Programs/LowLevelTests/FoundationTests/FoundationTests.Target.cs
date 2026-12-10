// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Linq;
using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class FoundationTestsTarget : TestTargetRules
{
	public FoundationTestsTarget(TargetInfo Target) : base(Target)
	{
		// Collects all tests decorated with #if WITH_LOW_LEVELTESTS from dependencies
		bWithLowLevelTestsOverride = true;
		bCompileWithPluginSupport = true;

		GlobalDefinitions.Add("CATCH_CONFIG_ENABLE_BENCHMARKING=1");

		bCompileAgainstCoreUObject = true;

		bCompileAgainstApplicationCore = true;

		// Tests using FRegexPattern/FRegexMatcher need ICU, otherwise the regex is a stub that never matches.
		// Desktop platforms run the tests from the workspace where the ICU data files already exist
		// (Engine/Content/Internationalization), other platforms would need them deployed.
		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Desktop))
		{
			bCompileICU = true;
		}
		
		// TestTargetRules force-enables the platform file stub on Android, but FoundationTests runs
		// real file I/O tests (System::Core::Misc::File*) that must reach the physical platform file.
		bUsePlatformFileStub = false;

		bool bIsEditorPlatform = UnrealBuildTool.Utils.GetPlatformsInClass(UnrealPlatformClass.Editor).Contains(Target.Platform);
		bBuildWithEditorOnlyData = bIsEditorPlatform
			&& (Target.Configuration == UnrealTargetConfiguration.Debug || Target.Configuration == UnrealTargetConfiguration.DebugGame || Target.Configuration == UnrealTargetConfiguration.Development);
	}
}
