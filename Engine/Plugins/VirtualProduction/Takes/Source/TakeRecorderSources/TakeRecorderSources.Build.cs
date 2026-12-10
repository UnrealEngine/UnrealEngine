// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
