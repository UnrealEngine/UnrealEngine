// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class VerseRuntimeTests : ModuleRules
{
	public VerseRuntimeTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("MainLoop");
		SetupVerse("/Verse.org/Tests/VerseRuntimeTests", VerseScope.InternalAPI);

		PublicIncludePathModuleNames.Add("Launch");

		PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Plugins/Solaris/Source/Solaris/Private")); // HACK to be able to test Solaris plugin private systems

		PrivateDependencyModuleNames.AddRange(new string[]{
			"VerseProgramHostServices",

			"ApplicationCore",
			"Core",
			"CoreUObject",
			"Projects",
			"Solaris",
			"VerseCompiler",
			"uLangCore",
			"uLangUE",
			"VerseNative",
			"VerseVMCodeGen",
			"SolarisBridge",
			"SolarisTestUtils",
		});

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
