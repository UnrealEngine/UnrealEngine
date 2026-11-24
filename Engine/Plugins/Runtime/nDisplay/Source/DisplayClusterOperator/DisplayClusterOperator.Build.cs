// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class DisplayClusterOperator : ModuleRules
{
	public DisplayClusterOperator(ReadOnlyTargetRules ROTargetRules) : base(ROTargetRules)
	{
		PrivateIncludePathModuleNames.AddRange([
			"LevelEditor",
			"MainFrame", // IMainFrameModule
		]);

		// Types used by the public script API (DisplayClusterOperatorEditorSubsystem.h)
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"EditorSubsystem",
				"Engine",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"DisplayCluster",
				"DisplayClusterConfiguration",

				"EditorFramework",
				"EditorStyle",
				"InputCore",
				"Kismet",
				"Projects",
				"Slate",
				"SlateCore",
				"SubobjectDataInterface",
				"SubobjectEditor",
				"ToolMenus",
				"ToolWidgets",
				"UnrealEd",
				"WorkspaceMenuStructure",
			});
	}
}
