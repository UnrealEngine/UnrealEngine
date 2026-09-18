// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EditorToolset : ModuleRules
{
	public EditorToolset(ReadOnlyTargetRules Target) : base(Target)
	{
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
				"BlueprintEditorLibrary",
				"BlueprintGraph",
				"CollectionManager",
				"ContentBrowser",
				"ContentBrowserData",
				"CoreUObject",
				"EditorFramework",
				"EditorScriptingUtilities",
				"EditorSubsystem",
				"EditorViewport",
				"Engine",
				"GraphEditor",
				"Json",
				"JsonUtilities",
				"Kismet",
				"LevelEditor",
				"MaterialEditor",
				"PropertyEditor",
				"RenderCore",
				"RHI",
				"SceneOutliner",
				"Slate",
				"SlateCore",
				"SourceControl",
				"StatusBar",
				"ToolsetRegistry",
				"ToolsetRegistryEditor",
				"UMG",
				"UMGEditor",
				"UnrealEd",
			}
			);
	}
}
