// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UnsavedAssetsTracker : ModuleRules
{
	public UnsavedAssetsTracker(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Engine",
				"EditorSubsystem",
				"SourceControl",
				"UncontrolledChangelists",
				"TypedElementFramework",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"CoreUObject",
				"SlateCore",
				"Slate",
				"UnrealEd",
			}
		);

		PrivateIncludePathModuleNames.AddRange(
			new string[]
			{
				"LevelEditor",
			}
		);
	}
}
