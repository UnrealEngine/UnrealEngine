// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class DisplayClusterColorGrading : ModuleRules
{
	public DisplayClusterColorGrading(ReadOnlyTargetRules ROTargetRules) : base(ROTargetRules)
	{
		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"LevelEditor",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"DisplayCluster",
				"DisplayClusterConfiguration",
				"DisplayClusterOperator",

				"ApplicationCore",
				"AppFramework",
				"ColorCorrectRegions",
				"ColorGradingEditor",
				"Core",
				"CoreUObject",
				"DetailCustomizations",
				"EditorFramework",
				"EditorStyle",
				"Engine",
				"InputCore",
				"Kismet",
				"ObjectMixerEditor",
				"PropertyEditor",
				"PropertyPath",
				"Slate",
				"SlateCore",
				"ToolWidgets",
				"UnrealEd",
				"WorkspaceMenuStructure",
			});
	}
}
