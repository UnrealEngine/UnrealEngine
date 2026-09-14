// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class DataLayerEditor : ModuleRules
{
	public DataLayerEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"LevelEditor",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"EditorFramework",
				"EditorWidgets",
				"EditorSubsystem",
				"PropertyEditor",
				"Engine",
				"InputCore",
				"Slate",
				"SlateCore",
				"UnrealEd",
				"DeveloperToolSettings",
				"SceneOutliner",
				"ToolMenus",
				"AssetTools",
				"ContentBrowserData"
			}
		);

		// This module needs AutoRTFM so disable the auto disable since its in a plugin.
		// The call to the delegate `OnObjectPropertyChanged` calls into here.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
	}
}
