// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class EntityModifiers : ModuleRules
{
	public EntityModifiers(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/SceneGraph", VerseScope.PublicAPI);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
				"uLangCore",
				"IrisCore",
				"NetCore",
				"VerseEngine",
				"VerseModifier",
				"VerseSimulationMetadata",
				"VerseSpatialMath",
				"EpicGamesEngineRestricted",
				"Execution",
			});

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Verse",
				"VerseNative",
				"Entity",
				"MassCore",
				"MassEntity",
				"Component",
			});

		if (Target.bBuildEditor || Target.bCompileAgainstEditor)
		{
			PrivateIncludePathModuleNames.AddRange([
				"UnrealEd",
			]);
		}
	}
}