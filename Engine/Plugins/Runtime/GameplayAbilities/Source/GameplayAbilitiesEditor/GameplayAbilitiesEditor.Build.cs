// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class GameplayAbilitiesEditor : ModuleRules
	{
		public GameplayAbilitiesEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"GameplayTasks",
					// UGameplayAbilitiesEditorSubsystem's public header
					"EditorSubsystem",
					"GameplayAbilities",
					"GameplayTags",
					"MovieScene",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					// ... add private dependencies that you statically link with here ...
					"AssetDefinition",
					"Core",
					"CoreUObject",
					"Engine",
					"EngineAssetDefinitions",
					"AssetTools",
					"ClassViewer",
					"GameplayTagsEditor",
					"GameplayTasksEditor",
					"InputCore",
					"PropertyEditor",
					"Slate",
					"SlateCore",					
					"BlueprintGraph",
					"Kismet",
					"GraphEditor",
					"LevelSequence",
					"MainFrame",
					"EditorFramework",
					"UnrealEd",
					"WorkspaceMenuStructure",
					"ContentBrowser",
					"EditorWidgets",
					"SourceControl",
					"SequencerCore",
					"Sequencer",
					"MovieSceneTools",
					"DataRegistry",
					"DataRegistryEditor",
					"ToolMenus",
					"ApplicationCore",
				}
			);

			PrivateIncludePathModuleNames.AddRange(
				new string[]
				{
					"LevelEditor",
				}
			);
		}
	}
}
