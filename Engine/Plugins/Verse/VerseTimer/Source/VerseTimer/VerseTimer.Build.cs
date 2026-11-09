// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class VerseTimer : ModuleRules
{
	public VerseTimer(ReadOnlyTargetRules Target) : base(Target)
	{
		bAllowUETypesInNamespaces = true;

		SetupVerse("/Verse.org/Verse", VerseScope.PublicAPI);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"EpicGamesEngineRestricted",
				"uLangCore",
				"VersePrint",
				"VerseRestricted",
				"VerseSimulation"
			});

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Verse",
				"VerseNative",
				"VerseSimulationMetadata"
			});
	}
}