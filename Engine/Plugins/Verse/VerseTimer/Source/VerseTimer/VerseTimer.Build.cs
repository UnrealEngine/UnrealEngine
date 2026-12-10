// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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