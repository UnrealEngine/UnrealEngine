// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MediaFrameworkUtilitiesEditor : ModuleRules
	{
		public MediaFrameworkUtilitiesEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"PropertyEditor"
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"ApplicationCore",
					"AssetRegistry",
					"AssetTools",
					"ClassViewer",
					"CommonMenuExtensions",
					"Core",
					"CoreUObject",
					"EditorFramework",
					"EditorStyle",
					"EditorWidgets",
					"Engine",
					"RenderCore",
					"InputCore",
					"Json",
					"JsonUtilities",
					"LevelEditor",
					"MainFrame",
					"MaterialEditor",
					"MediaAssets",
					"MediaFrameworkUtilities",
					"MediaIOCore",
                    "MediaPlayerEditor",
                    "MediaProfile",
                    "MediaProfileEditor",
                    "MediaUtils",
					"PlacementMode",
					"PropertyEditor",
					"SharedSettingsWidgets",
					"Slate",
					"SlateCore",
					"TimeManagement",
					"ToolMenus",
					"ToolWidgets",
					"UnrealEd",
					"WorkspaceMenuStructure",
				});
		}
	}
}
