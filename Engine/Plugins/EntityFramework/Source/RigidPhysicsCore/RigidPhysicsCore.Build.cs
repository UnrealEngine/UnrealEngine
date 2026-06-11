// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class RigidPhysicsCore : ModuleRules
{
	public RigidPhysicsCore(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/SceneGraph", VerseScope.PublicAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Execution",
				"EpicGamesEngineRestricted",
				"NetCore",
				"Verse",
				"VerseAssets",
				"VerseEngine",
				"VerseNative",
				"VerseSimulation",
				"VerseSimulationMetadata",
				"VerseSpatialMath",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"CoreUObject",
				"Engine",
				"Entity",
				"MassCore",
				"MassEngine",
				"MassEntity",
				"MassSignals",
				"TypedElementFramework",
				"uLangCore"
			}
		);

		SetupIrisSupport(Target);
		SetupModulePhysicsSupport(Target);
	}
}



