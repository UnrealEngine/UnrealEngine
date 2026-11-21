// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MarkingMenusLevelEditor : ModuleRules
{
	public MarkingMenusLevelEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"DeveloperSettings",
				"UnrealEd",
				"EditorViewport",
				"LevelEditor",
				"EditorInteractiveToolsFramework",
				"MarkingMenus",
			}
		);
	}
}
