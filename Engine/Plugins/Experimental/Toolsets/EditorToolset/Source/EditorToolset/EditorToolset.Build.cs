// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EditorToolset : ModuleRules
{
	public EditorToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// UBlueprintGraphEditor is BlueprintEditorLibrary's Python-facing Blueprint graph editing
		// API - a UCLASS reflected for the Python bridge, but its header lives in that module's
		// Private folder (not part of its public C++ surface) since nothing in C++ needed it
		// before now. BlueprintToolset is the first native consumer, and reimplementing its ~40
		// operations via a different API (FBlueprintEditorUtils/FKismetEditorUtilities) would
		// risk subtle behavioral drift from the exact logic Python has relied on; reaching into
		// the private header directly preserves 1:1 parity at the cost of a private-header
		// dependency on another module (the same tradeoff the porting playbook calls out for
		// cross-plugin private-header access).
		PrivateIncludePaths.Add(System.IO.Path.Combine(EngineDirectory, "Source", "Editor", "BlueprintEditorLibrary", "Private"));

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
