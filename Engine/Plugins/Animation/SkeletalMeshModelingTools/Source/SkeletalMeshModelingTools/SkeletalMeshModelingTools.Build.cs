// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SkeletalMeshModelingTools : ModuleRules
{
	public SkeletalMeshModelingTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetTools",
				"CommonMenuExtensions",
				"ContentBrowser",
				"Core",
				"CoreUObject",
				"DetailCustomizations",
				"EditorFramework",
				"EditorInteractiveToolsFramework",
				"EditorSubsystem",
				"Engine",
				"InputCore",
				"InteractiveToolsFramework",
				"MeshModelingTools",
				"MeshModelingToolsEditorOnly",
				"ModelingComponentsEditorOnly",
				"ModelingToolsEditorMode",
				"SkeletalMeshEditor",
				"SkeletalMeshUtilitiesCommon",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"ToolsetCore",
				"ToolWidgets",
				"UnrealEd",
				"StatusBar",
				"PropertyEditor",
				"AnimationCore",
				"AnimationWidgets",
				"ApplicationCore",
				"WidgetRegistration",
				"SkeletalMeshModifiers",
				"Persona",
				"MeshDescription",
				"StaticMeshDescription",
				"SkeletalMeshDescription",
				"GeometryCore",
				"ModelingComponents",
				"MeshConversion",
				"InterchangeEngine",
				"GeometryFramework",
				"EditorWidgets",
				"DeveloperSettings",
				"DynamicMesh", 
				"MeshModelingToolsEditorOnlyExp",
				"MeshModelingToolsExp",
				"ModelingEditorUI",
				"GeometryScriptingEditor",
				"Projects"
			}
		);

		ShortName = "SkelMeshModTools";
	}
}
