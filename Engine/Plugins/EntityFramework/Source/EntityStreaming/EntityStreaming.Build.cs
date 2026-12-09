// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
					"Cooker",
					"UnrealEd"
				});

			PrivateIncludePathModuleNames.AddRange(
				[
					"LevelEditor",
				]);
		}
	}
}



