// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseRefactoringTools : ModuleRules
{
	public VerseRefactoringTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;
		bRequiresImplementModule = false;

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"uLangCore",
				"VerseCompiler"
			}
		);

		bDisableAutoRTFMInstrumentation = true;

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
