// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class LiveLinkEditor : ModuleRules
	{
		public LiveLinkEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateIncludePathModuleNames.AddRange(
				new string[]
				{
					"LevelEditor",
				}
			);

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"LiveLinkAnimationCore",
					"LiveLinkInterface",
					"LiveLink",
					"SlateCore",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetDefinition",
					"AnimGraph",
					"AnimGraphRuntime",
					"AssetRegistry",
					"BlueprintGraph",
					"ClassViewer",
					"Core",
					"CoreUObject",
					"DetailCustomizations",
					"EditorStyle",
					"EditorViewport",
					"EditorWidgets",
					"Engine",
					"EngineAssetDefinitions",
					"InputCore",
					"KismetCompiler",
					"GraphEditor",
					"LiveLinkComponents",
					"LiveLinkDevice",
					"LiveLinkGraphNode",
					"LiveLinkMessageBusFramework",
					"LiveLinkMovieScene",
					"MessageLog",
					"MovieScene",
					"Persona",
					"PlacementMode",
					"Projects",
					"PropertyEditor",
					"Settings",
					"Sequencer",
					"Slate",
					"TimeManagement",
					"EditorFramework",
					"UnrealEd",
					"WorkspaceMenuStructure",
					"ToolMenus",
					"ToolWidgets",
				}
			);
		}
	}
}
