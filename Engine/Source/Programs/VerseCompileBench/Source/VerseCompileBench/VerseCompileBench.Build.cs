// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseCompileBench : ModuleRules
{
	public VerseCompileBench(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("MainLoop");
		SetupVerse("/Verse.org/Tests/VerseCompileBench", VerseScope.InternalAPI);

		PublicIncludePathModuleNames.Add("Launch");

		PrivateDependencyModuleNames.AddRange(new string[]{
			"ApplicationCore",
			"Core",
			"CoreUObject",
			"EpicGamesEngineRestricted",
			"EpicGamesTemporary",
			"Projects",
			"Solaris",
			"SolarisBridge",
			"uLangCore",
			"uLangUE",
			"Verse",
			"VerseCompileBenchCore",
			"VerseAssist",
			"VerseCompiler",
			"VerseNative",
			"VerseColors",
			"VerseProgramHostServices",
			"VerseRestricted",
			"VerseSimulationMetadata",
			"VerseSpatialMath",
		});

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
