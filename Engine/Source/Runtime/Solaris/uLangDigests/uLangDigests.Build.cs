// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class uLangDigests : ModuleRules
{
	public uLangDigests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;
		bRequiresImplementModule = false;
		BinariesSubFolder = "NotForLicensees";

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"VerseCompiler",
				"uLangCore",
				"uLangJSON",
			}
		);

		bDisableAutoRTFMInstrumentation = true;
		bInjectAutoRTFMAttributeDisables = true;

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
