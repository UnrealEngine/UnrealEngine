// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class CineAssemblyToolsEditor : ModuleRules
	{
		public CineAssemblyToolsEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateIncludePathModuleNames.AddRange([
				"LevelEditor",
				"MainFrame", // IMainFrameModule
			]);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"ApplicationCore",
					"AssetDefinition",
					"AssetRegistry",
					"AssetTools",
					"CineAssemblyTools",
					"CinematicCamera",
					"ClassViewer",
					"ContentBrowser",
					"ContentBrowserData",
					"Core",
					"CoreUObject",
					"DesktopPlatform",
					"DeveloperSettings",
					"DirectoryPlaceholder",
					"EditorSubsystem",
					"EditorWidgets",
					"Engine",
					"InputCore",
					"Json",
					"JsonUtilities",
					"LevelSequence",
					"LevelSequenceEditor",
					"MovieRenderPipelineCore",
					"MovieScene",
					"MovieSceneTools",
					"MovieSceneTracks",
					"NamingTokens",
					"NamingTokensUI",
					"Projects",
					"PropertyEditor",
					"Sequencer",
					"SequencerCore",
					"SharedSettingsWidgets",
					"Slate",
					"SlateCore",
					"SourceControl",
					"StructUtilsEditor",
					"TimeManagement",
					"TakeRecorder",
					"TakesCore",
					"ToolMenus",
					"ToolWidgets",
					"UniversalObjectLocator",
					"UnrealEd",
					"WorkspaceMenuStructure",
				}
			);

			// FCoreUObjectDelegates::OnObjectPropertyChanged is hit transactionally.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
		}
	}
}
