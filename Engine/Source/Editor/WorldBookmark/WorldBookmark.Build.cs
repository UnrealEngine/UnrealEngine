// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class WorldBookmark : ModuleRules
{
	public WorldBookmark(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"SlateCore",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"AssetDefinition",
				"AssetRegistry",
				"AssetTools",
				"ContentBrowser",
				"ContentBrowserData",
				"CoreUObject",
				"DeveloperSettings",
				"EditorFramework",
				"EditorSubsystem",
				"EditorConfig",
				"Engine",
				"InputCore",
				"Json",
				"JsonUtilities",
				"LevelEditor",
				"Projects",
				"PropertyEditor",
				"SceneOutliner",
				"SourceControl",
				"Slate",
				"ToolMenus",
				"ToolWidgets",
				"UncontrolledChangelists",
				"UnrealEd",
				"WorkspaceMenuStructure"
			}
		);
	}
}
