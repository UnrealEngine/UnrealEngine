// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TakeRecorderSources : ModuleRules
{
	public TakeRecorderSources(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
                "CinematicCamera",
                "Core",
				"CoreUObject",
				"InputCore",
				"LevelSequence",
                "MovieScene",
				"MovieSceneTracks",
				"SerializedRecorderInterface",
                "Slate",
				"SlateCore",
				"TakeRecorder",
				"TakeMovieScene"
			}
		);

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
				"Engine",
				"TakeTrackRecorders",
				"TakesCore"
			}
        );

		if (Target.bBuildEditor == true)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"EditorFramework",
					"AudioCaptureEditor",
					"LevelEditor",
					"LevelSequenceEditor",
					"SceneOutliner",
					"SequenceRecorder", // For FTimecodeBoneMethod
					"UnrealEd",
					"Sequencer",
				}
			);
		}
	}
}
