// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EntityRegistry : ModuleRules
{
	public EntityRegistry(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/SceneGraph", VerseScope.PublicAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Component",
				"Core",
				"Entity",
				"Execution",
				"MassCore",
				"MassEntity",
				"Verse",
				"VerseNative",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"CoreUObject",
				"Engine",
				"EpicGamesTemporary",
				"uLangCore",
				"VerseEngine",
			});
	}
}
