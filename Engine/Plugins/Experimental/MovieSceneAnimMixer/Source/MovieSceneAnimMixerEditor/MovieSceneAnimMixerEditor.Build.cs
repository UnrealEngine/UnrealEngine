// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MovieSceneAnimMixerEditor : ModuleRules
	{
		public MovieSceneAnimMixerEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"AnimationCore",
					"AnimGraph",
					"AnimGraphRuntime", 
					"Core",
					"CoreUObject",
					"SequencerCore",
					"Sequencer",
					"MovieSceneAnimMixer",
				}
			);
			
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry",
					"BlueprintGraph",
					"Engine",
					"InputCore",
					"Persona",
					"MovieScene",
					"MovieSceneAnimMixer",
					"MovieSceneTracks",
					"MovieSceneTools",
					"Sequencer",
					"SequencerCore",
					"SequencerWidgets",
					"Slate",
					"SlateCore",
					"UAF",
					"UAFEditor",
					"UAFUncookedOnly",
					"UnrealEd",
				}
			);
		}
	}
}