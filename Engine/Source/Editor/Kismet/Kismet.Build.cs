// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class Kismet : ModuleRules
{
	public Kismet(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.AddRange(
			new string[] { 
				"AssetRegistry", 
				"AssetTools",
                "BlueprintRuntime",
                "ClassViewer",
				"Analytics",
                "LevelEditor",
				"GameProjectGeneration",
				"SourceCodeAccess",
				"Sequencer", // ISequencerModule, name-loaded
				"SubobjectEditor", // ISubobjectEditorWidget impl + ISubobjectEditorBridge, name-loaded
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AppFramework",
				"Core",
				"CoreUObject",
				"FieldNotification",
				"ApplicationCore",
				"Slate",
				"SlateCore",
				"EditorStyle",
				"EditorViewport",
				"EditorWidgets",
				"Engine",
				"Json",
				"MessageLog",
				"EditorFramework",
				"UnrealEd",
				"DeveloperToolSettings",
				"GraphEditor",
				"KismetWidgets",
				"KismetCompiler",
				"BlueprintGraph",
				"BlueprintEditorLibrary",
				"AnimGraph",
				"PropertyEditor",
				"SourceControl",
				"SharedSettingsWidgets",
				"InputCore",
				"EngineSettings",
				"Projects",
				"JsonUtilities",
				"DesktopPlatform",
				"HotReload",
				"JsonObjectGraph",
				"UMG", // for SBlueprintDiff
				"WorkspaceMenuStructure",
				"DeveloperSettings",
				"ToolMenus",
				"Sockets",
				"SubobjectDataInterface",
				"ToolWidgets",
				"TraceLog",
				"GameplayTags",
				"InteractiveToolsFramework",
				"TypedElementRuntime"
			}
			);

		// we only 'need' live coding so that we can clear cached 
		// native visibility information when a live coding event 
		// occurs:
		if (Target.bWithLiveCoding)
		{
			PrivateDependencyModuleNames.Add("LiveCoding");
		}

		DynamicallyLoadedModuleNames.AddRange(
            new string[] {
                "BlueprintRuntime",
                "ClassViewer",
				"Documentation",
				"GameProjectGeneration",
				"Merge",
				"SubobjectEditor",
			}
            );

		// Circular references that need to be cleaned up
		CircularlyReferencedDependentModules.AddRange(
			[
				"BlueprintGraph",
				"KismetCompiler",
			]
		);
	}
}
