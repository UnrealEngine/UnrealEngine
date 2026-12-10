// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
