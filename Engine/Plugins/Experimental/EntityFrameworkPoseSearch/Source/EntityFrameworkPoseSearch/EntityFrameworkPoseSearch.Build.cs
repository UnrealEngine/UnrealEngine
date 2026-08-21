// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EntityFrameworkPoseSearch : ModuleRules
{
	public EntityFrameworkPoseSearch(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Component",
				"Core",
				"CoreUObject",
				"Entity",
				"EntitySkeletalAnimation",
				"PoseSearch",
				"Verse",
				"VerseModifier",
				"VerseNative",
				"VerseSimulation",
			});
	}
}
