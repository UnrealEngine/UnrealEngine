// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WaterAdvancedEditor : ModuleRules
{
	public WaterAdvancedEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"InputCore",
				"Slate",
				"SlateCore",
				"EditorStyle",
				"UnrealEd",
				"LevelEditor",
				"EditorFramework",
				"InteractiveToolsFramework",
				"EditorInteractiveToolsFramework",
				"WaterAdvanced",
				"Water",
			}
		);
	}
}
