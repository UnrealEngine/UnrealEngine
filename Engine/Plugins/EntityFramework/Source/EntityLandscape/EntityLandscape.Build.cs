// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class EntityLandscape : ModuleRules
{
	public EntityLandscape(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/SceneGraph", VerseScope.PublicAPI);

		PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "Public"));
		PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Entity",
				"VerseNative"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ActorEntity",
				"Core",
				"Engine",
				"Verse",
				"VerseSimulation",
				"VerseAssets",
				"Component", 
				"Landscape"
			});

		if (Target.bBuildEditor || Target.bCompileAgainstEditor)
		{
			PrivateIncludePathModuleNames.AddRange([
				"UnrealEd",
			]);
		}
	}
}