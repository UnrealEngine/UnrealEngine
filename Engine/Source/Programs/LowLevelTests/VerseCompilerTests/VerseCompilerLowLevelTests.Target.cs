// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class VerseCompilerLowLevelTestsTarget : TestTargetRules
{
	public VerseCompilerLowLevelTestsTarget(TargetInfo Target) : base(Target)
	{
		GlobalDefinitions.Add("VK_FRAMEWORK=1");

		bBuildWithEditorOnlyData = true;

		bCompileAgainstApplicationCore = true;
		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = false;
		bBuildWithEditorOnlyData = true;

		bUseVerseBPVM = false;
		bUseAutoRTFMCompiler = false;

		bMockEngineDefaults = true;

		bWarningsAsErrors = true;
	}
}
