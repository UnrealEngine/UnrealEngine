// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class EntitySequencer : ModuleRules
{
	public EntitySequencer(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse();

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AssetRegistry",
				"Core",
				"CoreUObject",
				"Engine",
				"Entity",
				"EntityLevel",
				"EpicGamesEngineRestricted",
				"EpicGamesTemporary",
				"MovieScene",
				"MovieSceneTracks",
				"uLangCore",
				"uLangUE",
				"Verse",
				"VerseAssets",
				"VerseEngine",
				"VerseNative",
				"VerseSpatialMath",
			}
		);
	}
}

