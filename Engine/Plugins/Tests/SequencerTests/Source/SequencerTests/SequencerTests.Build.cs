// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SequencerTests : ModuleRules
{
	public SequencerTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AssetRegistry",
			"AssetTools",
			"Core",
			"CoreUObject",
			"Engine",
			"LevelSequence",
			"LevelSequenceEditor",
			"ModularTestFramework",
			"MovieScene",
			"MovieSceneTools",
			"MovieSceneTracks",
			"PropertyEditor",
			"Sequencer",
			"Slate",
			"UnrealEd",
		});
	}
}
