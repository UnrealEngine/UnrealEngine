// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class VerseModifier : ModuleRules
{
	public VerseModifier(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org", VerseScope.PublicAPI);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"uLangCore",
				"VerseRestricted",
				"VerseSimulationMetadata",
				"EpicGamesEngineRestricted",
			});

		// Nothing here uses Iris directly; programs without the engine skip linking it.
		if (Target.bCompileAgainstEngine)
		{
			PrivateDependencyModuleNames.Add("IrisCore");
		}

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Verse",
				"VerseNative"
			});
	}
}