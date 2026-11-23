// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseCompileBench : ModuleRules
{
	public VerseCompileBench(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/Tests/VerseCompileBench", VerseScope.InternalAPI);

		PrivateDependencyModuleNames.AddRange(new string[]{
			"MainLoop",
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
