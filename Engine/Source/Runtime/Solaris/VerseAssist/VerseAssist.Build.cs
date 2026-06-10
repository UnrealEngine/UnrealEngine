// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseAssist : ModuleRules
{
	public VerseAssist(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;
		bRequiresImplementModule = false;
		BinariesSubFolder = "NotForLicensees";

		PublicDependencyModuleNames.AddRange(
			new string[] {
 				"Core",
				"uLangCore",
				"uLangLSP",
				"uLangJSON",
				"VerseCompiler",
			}
		);

		bDisableAutoRTFMInstrumentation = true;
		bInjectAutoRTFMAttributeDisables = true;

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
