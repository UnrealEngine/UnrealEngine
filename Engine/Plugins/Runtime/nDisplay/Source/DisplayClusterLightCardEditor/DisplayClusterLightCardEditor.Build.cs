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

		// Types used by the public script API (DisplayClusterLightCardEditorSubsystem.h, LightCardTemplates/DisplayClusterLightCardTemplate.h)
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"DisplayCluster",
				"DisplayClusterLightCardExtender",
				"EditorSubsystem",
				"Engine",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {

				"AdvancedPreviewScene",
				"ApplicationCore",
				"AppFramework",
				"DisplayClusterConfiguration",
				"DisplayClusterOperator",
				"DisplayClusterLightCardEditorShaders",
				"DisplayClusterScenePreview",
				"EditorFramework",
				"EditorStyle",
				"EditorViewport",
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
