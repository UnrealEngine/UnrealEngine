// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class Component : ModuleRules
{
	public Component(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/SceneGraph", VerseScope.PublicAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"EntitySimulation",
				"EpicGamesEngineRestricted",
				"EpicGamesTemporary", // needed for Vector2
				"Execution",
				"LocalizableMessage",
				"NetCore",
				"Verse",
				"VerseAssets",
				"VerseEngine",
				"VerseNative",
				"VersePredicts",
				"VerseSimulation",
				"VerseSimulationMetadata",
				"VerseSpatialMath",
				"VerseTags",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AudioExtensions",
				"CoreUObject",
				"Engine",
				"Entity",
				"Foliage",
				"MassCore",
				"MassEntity",
				"MassSignals",
				"MassEngine",
				"MeshDescription",
				"Niagara",
				"RenderCore",
				"RHI",
				"StateStream",
				"StaticMeshDescription",
				"TypedElementFramework",
				"UIFramework",
				"uLangCore",
				"VerseColors",
				"VerseModifier",
				"VerseRestricted", // sticky_event
			}
		);

		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"EntitySkeletalAnimation",
			}
		);

		SetupIrisSupport(Target);
		SetupModulePhysicsSupport(Target);
	}
}



