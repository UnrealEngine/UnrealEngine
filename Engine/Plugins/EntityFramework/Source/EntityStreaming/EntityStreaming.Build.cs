// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class EntityStreaming : ModuleRules
{
	public EntityStreaming(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/SceneGraph", VerseScope.PublicAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"VerseEngine",
				"VerseNative",
				"VerseSpatialMath",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"CoreUObject",
				"Engine",
				"Entity",
				"VerseAssets",
				"VerseSimulationMetadata",
			});

		if (Target.Type == TargetType.Editor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Component",
					"MeshMergeUtilities",
					"RigidPhysicsCore",
					"UnrealEd"
				});

			PrivateIncludePathModuleNames.AddRange(
				[
					"LevelEditor",
				]);
		}
	}
}



