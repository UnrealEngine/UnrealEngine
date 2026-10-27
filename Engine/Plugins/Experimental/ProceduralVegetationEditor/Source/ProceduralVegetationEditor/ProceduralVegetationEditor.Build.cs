// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class ProceduralVegetationEditor : ModuleRules
{
	public ProceduralVegetationEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Included by the public UProceduralVegetationEditorSubsystem and ProceduralVegetationEditorTypes headers.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AsyncFunctionResult",
				"EditorSubsystem",
				"ToolsetCore"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AdvancedPreviewScene",
				"AssetDefinition",
				"AssetRegistry",
				"AssetTools",
				"Chaos",
				"ContentBrowser",
				"ContentBrowserData",
				"Core",
				"CoreUObject",
				"CurveEditor",
				"DataflowEditor",
				"EditorFramework",
				"EditorWidgets",
				"Engine",
				"GeometryCore",
				"GeometryFramework",
				"InputCore",
				"InteractiveToolsFramework",
				"Json",
				"JsonUtilities",
				"LevelEditor",
				"MeshConversion",
				"MeshConversionEngineTypes",
				"MeshDescription",
				"ModelingComponents",
				"PCG",
				"PCGEditor",
				"PackagesDialog",
				"ProceduralVegetation",
				"Projects",
				"PropertyEditor",
				"RHI",
				"RenderCore",
				"SkeletalMeshDescription",
				"Slate",
				"SlateCore",
				"StaticMeshDescription",
				"ToolMenus",
				"ToolWidgets",
				"UnrealEd",
				"WorkspaceMenuStructure"
			}
		);

		if (Directory.Exists(Path.Combine(EngineDirectory, "Source", "Editor", "EditorViewport")))
		{
			PrivateDependencyModuleNames.Add("EditorViewport");
		}
	}
}
