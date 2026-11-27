// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseTestIncremental : ModuleRules
{
	public VerseTestIncremental(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[] {
			"Core",
			"NessCore",
			"uLangCore",
			"VerseCompiler",
			"VerseProgramHostServices",
		});

		AutoRTFM.DefaultMode = AutoRTFMMode.Disabled;

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
