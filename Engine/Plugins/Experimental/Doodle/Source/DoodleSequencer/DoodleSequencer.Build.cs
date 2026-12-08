// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DoodleSequencer : ModuleRules
{
	public DoodleSequencer(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Doodle",
				"DoodleEditor",
				"DoodleMovieScene",
				"Engine",
				"InputCore",
				"LevelSequence",
				"MovieScene",
				"MovieSceneTracks",
				"Sequencer",
				"SequencerCore",
				"Slate",
				"SlateCore",
				"UnrealEd",
			}
		);
	}
}
