// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ProceduralVegetationEditor : ModuleRules
{
	public ProceduralVegetationEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				// ... add other public dependencies that you statically link with here ...
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AdvancedPreviewScene",
				"AssetDefinition",
				"AssetTools",
				"Chaos",
				"ContentBrowser",
				"ContentBrowserData",
				"Core",
				"CoreUObject",
				"DataflowEditor",
				"Engine",
				"Fab",
				"GeometryCollectionEngine",
				"GeometryCore",
				"GeometryFramework",
				"InputCore",
				"InterchangeCore",
				"InterchangeEngine",
				"InterchangeFactoryNodes",
				"InterchangeNodes",
				"InterchangePipelines",
				"Json",
				"JsonUtilities",
				"LevelEditor",
				"ProceduralVegetation",
				"MeshConversionEngineTypes",
				"PCG",
				"PCGEditor",
				"Projects",
				"RenderCore",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"ToolWidgets",
				"UnrealEd"
			}
		);
	}
}