// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class UMGEditor : ModuleRules
{
	public UMGEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		OverridePackageType = PackageOverrideType.EngineDeveloper;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"FieldNotification",
				"SequencerCore",
				"Sequencer",
				"EditorSubsystem",
				"ToolsetCore",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AssetDefinition",
				"AssetRegistry",
				"ClassViewer",
				"Core",
				"CoreUObject",
				"ContentBrowser",
				"ContentBrowserData",
				"ApplicationCore",
				"InputCore",
				"Engine",
				"AssetTools",
				"EditorConfig",
				"EditorFramework",
				"InteractiveToolsFramework",
				"UnrealEd", // for Asset Editor Subsystem
				"KismetWidgets",
				"EditorWidgets",
				"BlueprintGraph",
				"GraphEditor",
				"Kismet",  // for FWorkflowCentricApplication
				"Projects",
				"PropertyPath",
				"PropertyEditor",
				"UMG",
				"EditorStyle",
				"Slate",
				"SlateCore",
				"SlateRHIRenderer",
				"StructViewer",
				"StructUtilsEditor",
				"StatusBar",
				"MessageLog",
				"MovieScene",
				"MovieSceneTools",
                "MovieSceneTracks",
				"DetailCustomizations",
                "Settings",
				"RenderCore",
                "TargetPlatform",
				"TimeManagement",
				"GameProjectGeneration",
				"PropertyPath",
				"ToolMenus",
				"SlateReflector",
				"DeveloperSettings",
				"ImageCore",
				"ImageWrapper",
				"ToolWidgets",
				"WorkspaceMenuStructure"
			}
			);
	}
}
