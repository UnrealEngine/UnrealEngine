// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AnimMarkingMenus : ModuleRules
{
	public AnimMarkingMenus(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				// The pivot entry calls UInteractiveToolManager directly.
				"InteractiveToolsFramework",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"UnrealEd",
				"LevelEditor",
				"ControlRig",
				"ControlRigEditor",
				"MarkingMenus",
				"MarkingMenusLevelEditor",
				// The Blend Sliders menu: names and its submenu entry.
				"MarkingMenusSequencer",
				// ControlRigEditMode.h includes IPersonaEditMode.h, and ControlRigEditor depends on Persona only privately.
				"Persona",
			}
		);
	}
}
