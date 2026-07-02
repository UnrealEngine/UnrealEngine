// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class DisplayClusterLightCardEditor : ModuleRules
{
	public DisplayClusterLightCardEditor(ReadOnlyTargetRules ROTargetRules) : base(ROTargetRules)
	{
		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"LevelEditor",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {

				"AdvancedPreviewScene",
				"ApplicationCore",
				"AppFramework",
				"Core",
				"CoreUObject",
				"DisplayCluster",
				"DisplayClusterConfiguration",
				"DisplayClusterOperator",
				"DisplayClusterLightCardExtender",
				"DisplayClusterLightCardEditorShaders",
				"DisplayClusterScenePreview",
				"EditorFramework",
				"EditorStyle",
				"EditorViewport",
				"Engine",
				"InputCore",
				"OpenCV",
				"OpenCVHelper",
				"ProceduralMeshComponent",
				"PropertyEditor",
				"RenderCore",
				"Renderer",
				"RHI",
				"SceneOutliner",
				"Slate",
				"SlateCore",
				"UMG",
				"UnrealEd",
				"ToolMenus",
				"ToolWidgets",
				"WorkspaceMenuStructure"
			});

		PrivateIncludePaths.AddRange(
			new string[] {
			}
		);
	}
}
