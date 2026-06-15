// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseCompilerCmd : ModuleRules
{
	public VerseCompilerCmd(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[] {
			"Core",
			"uLangCore",
			"uLangJSON",
			"VerseCompiler",
			"VerseJsonInterfaceGen",
			"VerseNativeInterfaceGen",
			"VerseProgramHostServices",
		});

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
