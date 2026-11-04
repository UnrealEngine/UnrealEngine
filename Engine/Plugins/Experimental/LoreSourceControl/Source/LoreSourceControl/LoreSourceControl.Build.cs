// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LoreSourceControl : ModuleRules
{
	public LoreSourceControl(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"AssetManagerEditor",
				"AssetDefinition",
				"AssetTools",
				"AssetRegistry",
				"Core",
				"CoreUObject",
				"ContentBrowser",
				"DirectoryWatcher",
				"EditorFramework",
				"EditorStyle",
				"Engine",
				"FileUtilities",
				"HTTP",
				"InputCore",
				"Json",
				"JsonUtilities",
				"Lore",
				"LoreCore",
				"Projects",
				"PropertyEditor",
				"LoreSourceControlSlate",
				"Slate",
				"SlateCore",
				"SolarisEditor",
				"SourceControl",
				"SourceControlWindows",
				"SQLiteCore",
				"ToolMenus",
				"StatusBar",
				"ToolWidgets",
				"TypedElementFramework",
				"UnrealEd",
				"UnsavedAssetsTracker",
			}
		);

		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"LevelEditor",
			}
		);

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		// This module needs AutoRTFM so disable the auto-disable since its in an editor plugin.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
	}
}
