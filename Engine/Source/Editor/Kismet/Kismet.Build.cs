// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class Kismet : ModuleRules
{
	public Kismet(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module subscribes to FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate, FCoreUObjectDelegates::OnAssetLoaded and FCoreUObjectDelegates::OnObjectPropertyChanged. These delegates can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		// Public: BlueprintEditorModule.h derives IBlueprintEditor from BlueprintGraph's
		// IK2BlueprintEditorContext, so consumers need BlueprintGraph's include paths.
		PublicDependencyModuleNames.AddRange(
			[
				"BlueprintGraph",
			]
		);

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
	}
}
