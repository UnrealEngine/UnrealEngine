// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class PCGEditor : ModuleRules
	{
		public PCGEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"Projects",
					"Engine",
					"CoreUObject",
					"PlacementMode", 
					"PCG"
				});

			if (Target.WithAutomationTests)
			{
				PublicDependencyModuleNames.AddRange(
					new string[]
					{
						"LevelEditor"
					});
			}

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AdvancedPreviewScene",
					"AppFramework",
					"ApplicationCore",
					"AssetDefinition",
					"AssetRegistry",
					"AssetTools",
					"BlueprintGraph",
					"ContentBrowser",
					"ContentBrowserData",
					"DesktopWidgets",
					"DetailCustomizations",
					"DeveloperSettings",
					"EditorFramework",
					"EditorScriptingUtilities",
					"EditorStyle",
					"EditorSubsystem",
					"EditorWidgets",
					"GameProjectGeneration",
					"GraphEditor",
					"InputCore",
					"InteractiveToolsFramework",
					"Kismet",
					"KismetWidgets",
					"LevelEditor",
					"PropertyEditor",
					"RHI",
					"RenderCore",
					"SceneOutliner",
					"Slate",
					"SlateCore",
					"SourceControl",
					"StatusBar",
					"StructUtilsEditor",
					"ToolMenus",
					"ToolWidgets",
					"TypedElementFramework",
					"TypedElementRuntime",
					"UnrealEd",
					"WidgetRegistration", 
					"ModelingComponents",
					"ModelingComponentsEditorOnly",
					"Landscape",
					"GeometryCore",
					"GeometryFramework"
				});
			
			// @todo_pcg
			// Set to 1 for development where each tool graph creates a button
			// Remove again when we settle on a definitive UI
			PrivateDefinitions.Add("USE_PCG_MODE_GRAPHS_AS_BUTTONS=0");
		}
	}
}
