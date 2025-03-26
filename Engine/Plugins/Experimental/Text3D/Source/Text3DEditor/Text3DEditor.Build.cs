// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class Text3DEditor : ModuleRules
{
	public Text3DEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"EditorFramework",
			"Projects",
			"SlateCore",
			"Slate",
			"Text3D",
			"UnrealEd",
		});
	}
}
