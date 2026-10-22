// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MovieSceneAnimMixerScripting : ModuleRules
	{
		public MovieSceneAnimMixerScripting(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"AsyncFunctionResult",
					"MovieScene",
					"MovieSceneTracks",
					"ToolsetCore",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"CoreUObject",
					"AssetRegistry",
					"AssetTools",
					"Engine",
					"LevelSequenceEditor",
					"LevelSequence",
					"MovieSceneAnimMixer",
					"MovieSceneAnimMixerEditor",
					"Sequencer",
					"SequencerScripting",
					"Slate",
					"SlateCore",
					"UAF",
					"UAFAnimNode",
					"UnrealEd",
				}
			);
		}
	}
}
