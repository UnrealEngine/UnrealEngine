// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

