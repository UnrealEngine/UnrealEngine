// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System;
using System.IO;

public class EntityLevel : ModuleRules
{
	public EntityLevel(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/SceneGraph", VerseScope.PublicAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Entity",
				"Component",
				"MassCore",
				"MassEntity",
				"VerseAssets",
				"Execution",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"CoreUObject",
				"Engine",
				"EntityStreaming",
				"EpicGamesTemporary", // needed for Vector2
				"uLangCore",
				"Verse",
				"VerseNative",
				"VerseColors",
				"VerseEngine",
				"VerseSpatialMath",
			});

		if (Target.bBuildEditor == true)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
				"UnrealEd",
				"BlueprintGraph",
				"Solaris",
				"SolarisEditor",
				"TypedElementFramework",
				"TedsVerseEntityFields",
			});

			// Only enables the integration. If TEDS isn't enabled the integration has nothing to call into.
			PublicDefinitions.Add("WITH_TEDS_PREFAB_INTEGRATION");
		}
	}
}



