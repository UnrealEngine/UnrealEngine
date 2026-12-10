// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
