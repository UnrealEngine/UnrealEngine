// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LevelSequenceEditor : ModuleRules
{
	public LevelSequenceEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		// FLevelSequenceEditorSpawnRegister subscribes to FCoreUObjectDelegates::OnObjectModified,
		// which can broadcast inside AutoRTFM transactions.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PrivateIncludePaths.AddRange(
			new string[] {
                "../../../../Source/Editor/UnrealEd/Private", // TODO: Fix this, for now it's needed for the fbx exporter
				}
			);

        DynamicallyLoadedModuleNames.AddRange(
            new string[] {
				"PlacementMode",
			}
        );

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"AsyncFunctionResult",
				"SequencerScripting",
				"SequencerScriptingEditor",
				"ToolsetCore",
			}
		);
        
        PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"AppFramework",
				"AssetRegistry",
				"AssetTools",
                "LevelSequence",
				"BlueprintGraph",
                "CinematicCamera",
				"ClassViewer",
				"Constraints",
				"ContentBrowser",
				"Core",
				"CoreUObject",
				"CurveEditor",
				"EditorFramework",
				"EditorSubsystem",
				"EditorViewport",
				"Engine",
                "InputCore",
                "Kismet",
				"LevelEditor",
				"MovieScene",
                "MovieSceneTools",
				"MovieSceneTracks",
				"Projects",
                "PropertyEditor",
				"SequencerCore",
				"Sequencer",
                "Slate",
                "SlateCore",
				"SceneOutliner",
                "UnrealEd",
                "VREditor",
				"TimeManagement",
				"ToolMenus",
				"ToolWidgets",
				"AssetDefinition",
				"UniversalObjectLocator"
			}
		);

		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"AssetTools",
				"PlacementMode",
                "Settings",
                "MovieSceneCaptureDialog",
				"DesktopPlatform",
			}
		);

        PrivateIncludePaths.AddRange(
            new string[] {
				"LevelSequenceEditor/Private/AssetTools",
				"LevelSequenceEditor/Private/Factories",
                "LevelSequenceEditor/Private/Misc",
				"LevelSequenceEditor/Private/Styles",
			}
        );

		AddEngineThirdPartyPrivateStaticDependencies(Target, "FBX");
	}
}
