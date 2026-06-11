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
				"RigidPhysicsCore",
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
				"CoreUObject",
				"Engine",
				"Entity",
				"Foliage",
				"MassCore",
				"MassEntity",
				"MassSignals",
				"MassEngine",
				"Niagara",
				"RenderCore",
				"RHI",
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



