// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System;
using System.IO;

public class ActorEntity : ModuleRules
{
	public ActorEntity(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/SceneGraph", VerseScope.PublicAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Engine",
				"Entity",
				"EntitySimulation",
				"Verse",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Component",
				"Core",
				"CoreUObject",
				"EntityLevel",
				"EpicGamesTemporary", // needed for Vector2
				"Execution",
				"Landscape",
				"MassCore",
				"MassEntity",
				"NetCore",
				"Niagara",
				"uLangCore",
				"VerseAssets",
				"VerseColors",
				"VerseEngine",
				"VerseNative",
				"VerseSpatialMath",
				"VerseTags",
			}
		);

		SetupIrisSupport(Target);
	}
}
