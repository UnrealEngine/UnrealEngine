// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseNativeInterfaceGen : ModuleRules
{
    public VerseNativeInterfaceGen(ReadOnlyTargetRules Target)
        : base(Target)
    {
		string[] DependencyModuleNames = new string[]{
			"Core",
			"CoreUObject",
			"uLangCore",
			"uLangUE",
			"VerseCompiler",
			"VerseProgramHostServices"
		};
        PrivateDependencyModuleNames.AddRange(DependencyModuleNames);
		PublicDefinitions.Add("_CRT_SECURE_NO_WARNINGS=1");

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
