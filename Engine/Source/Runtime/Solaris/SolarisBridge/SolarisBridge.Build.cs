// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SolarisBridge : ModuleRules
{
	public SolarisBridge( ReadOnlyTargetRules Target ) : base(Target)
	{
		bRequiresImplementModule = true;
		BinariesSubFolder = "NotForLicensees";
		PublicDependencyModuleNames.AddRange(new string[]{
			"VerseCompiler",
			"uLangCore",
			"uLangDigests"
		});
		PrivateDependencyModuleNames.AddRange(new string[]{
			"Core",
		});

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
