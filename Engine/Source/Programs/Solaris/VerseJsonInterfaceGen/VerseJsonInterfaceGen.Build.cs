// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseJsonInterfaceGen : ModuleRules
{
    public VerseJsonInterfaceGen(ReadOnlyTargetRules Target)
        : base(Target)
    {
		string[] DependencyModuleNames = new string[]{
			"Core",
			"uLangJSON",
			"uLangDigests",
			"VerseCompiler",
			"uLangCore",
			"VerseProgramHostServices"
		};
        PrivateDependencyModuleNames.AddRange(DependencyModuleNames);

		PrivateDefinitions.Add(string.Format("BUILD_VERSION=\"{0}\"", Target.BuildVersion));

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
