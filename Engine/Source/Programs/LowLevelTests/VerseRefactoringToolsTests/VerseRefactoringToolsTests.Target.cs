// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class VerseRefactoringToolsTestsTarget : TestTargetRules
{
	public VerseRefactoringToolsTestsTarget(TargetInfo Target) : base(Target)
	{
		GlobalDefinitions.Add("VK_FRAMEWORK=1");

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
