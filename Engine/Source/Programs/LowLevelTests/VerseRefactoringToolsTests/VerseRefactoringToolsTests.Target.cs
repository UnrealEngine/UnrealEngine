// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
