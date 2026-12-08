// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class ColorGradingEditor : ModuleRules
{
	public ColorGradingEditor(ReadOnlyTargetRules ROTargetRules) : base(ROTargetRules)
	{
		// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AdvancedWidgets",
				"SceneOutliner",
				"ObjectMixerEditor"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"AppFramework",
				"Core",
				"CoreUObject",
				"CinematicCamera",
				"DetailCustomizations",
				"EditorFramework",
				"EditorStyle",
				"Engine",
				"InputCore",
				"LevelEditor",
				"PropertyEditor",
				"PropertyPath",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"ToolWidgets",
				"UnrealEd",
				"WorkspaceMenuStructure",
			});
	}
}
