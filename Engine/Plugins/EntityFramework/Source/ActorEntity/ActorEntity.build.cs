// Copyright Epic Games, Inc. All Rights Reserved.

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
				"RigidPhysicsCore",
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
