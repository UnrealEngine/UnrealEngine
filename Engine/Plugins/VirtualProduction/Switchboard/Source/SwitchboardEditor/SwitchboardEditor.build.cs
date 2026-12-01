// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SwitchboardEditor : ModuleRules
{
	public SwitchboardEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		// Types used by the public script API (SwitchboardEditorSubsystem.h, SwitchboardTypes.h)
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"EditorSubsystem",
				"Engine",
			});

		// UE_PYTHON_DIR: the engine's Python folder for this build (include path only: Python isn't linked)
		PrivateIncludePathModuleNames.Add("Python3");

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AssetRegistry",
				"Blutility",
				"DesktopPlatform",
				
				"InputCore",
				"Json",
				"JsonUtilities",
				"MessageLog",
				"Projects",
				"PropertyEditor",
				"Settings",
				"Slate",
				"SlateCore",
				"SwitchboardCommon",
				"ToolMenus",
				"ToolWidgets",
				"UnrealEd",
			});

		PrivateIncludePathModuleNames.AddRange(
			new string[]
			{
				"LevelEditor",
			});

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PrivateDefinitions.Add("SWITCHBOARD_SHORTCUTS=1");
		}
		else
		{
			PrivateDefinitions.Add("SWITCHBOARD_SHORTCUTS=0");
		}
	}
}
