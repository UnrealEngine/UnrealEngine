// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TakeRecorder : ModuleRules
{
	public TakeRecorder(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AppFramework",
				"AssetRegistry",
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				"LevelSequence",
				"MovieScene",
				"TakesCore",
				"TakeMovieScene",
				"TimeManagement",
				"Settings",
				"Slate",
				"SlateCore",
				"Analytics",
				"ToolMenus",
				"ToolWidgets",
				"NamingTokens",
			}
		);

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"UMG",
                "TakeTrackRecorders",
                "SerializedRecorderInterface",
				"TraceLog"
            }
        );

		PublicIncludePathModuleNames.AddRange(
			new string[]
			{
				"TakeRecorderNamingTokens"
			}
		);

		if (Target.bBuildEditor == true)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"AssetDefinition",
					"ContentBrowser",
					"ClassViewer",
					"EditorStyle",
					"EditorWidgets",
					"LevelEditor",
					"MovieSceneTools",
					"PropertyEditor",
					"EditorFramework",
					"UnrealEd",
					"WorkspaceMenuStructure",
					"SequencerCore",
					"NamingTokensUI",
				}
			);

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"EditorSubsystem",
					"Sequencer"
				}
			);
		}
	}
}
