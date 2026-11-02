// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EditorToolset : ModuleRules
{
	public EditorToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		// UE 5.9 compat (MCP-6): selects the 5.9 side of this module's compat hunks (Engine/Extras/UE59/ports/tools.md)
		PrivateDefinitions.Add("UE59_COMPAT=1");
		ForceIncludeFiles.Add(System.IO.Path.Combine(ModuleDirectory, "Private", "UE59Compat.h"));

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetRegistry",
				"AssetTools",
				"AsyncFunctionResult",
				"AudioEditor",
				"BlueprintEditorLibrary",
				"BlueprintGraph",
				"BlueprintMaterialTextureNodes",
				"CollectionManager",
				"ContentBrowser",
				"ContentBrowserData",
				"CoreUObject",
				"DataLayerEditor",
				"DataValidation",
				"EditorFramework",
				"EditorScriptingUtilities",
				"EditorSubsystem",
				"EditorViewport",
				"Engine",
				"GraphEditor",
				"ImageCore",
				"ImageWrapper",
				"InterchangeEditor",
				"InterchangeEngine",
				"InterchangePipelines",
				"Json",
				"JsonUtilities",
				"Kismet",
				"LevelEditor",
				"MaterialEditor",
				"PhysicsCore",
				"PropertyEditor",
				"RenderCore",
				"RHI",
				"SceneOutliner",
				"Slate",
				"SlateCore",
				"SkeletalMeshEditor",
				"SourceControl",
				"SourceControlWindows",
				"StaticMeshEditor",
				"StatusBar",
				"SubobjectDataInterface",
				"ToolsetCore",
				"ToolsetRegistry",
				"ToolsetRegistryEditor",
				"UMG",
				"UMGEditor",
				"UnrealEd",
				"UserAssetTagsEditor",
			}
			);
	}
}
