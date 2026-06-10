// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VplTextBuffer : ModuleRules
{
	public VplTextBuffer(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;
		bRequiresImplementModule = false;
		BinariesSubFolder = "NotForLicensees";

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"uLangCore",
				"VerseCompiler",
			}
		);

		bDisableAutoRTFMInstrumentation = true;

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
