// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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