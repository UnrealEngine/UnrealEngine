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
					"Core",
					"CoreUObject",
					"Engine",
					"MovieScene",
					"AnimGraph",
					"AnimationCore",
					"AnimGraphRuntime", 
					"MovieSceneAnimMixer",
				}
			);
			
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"BlueprintGraph"
				}
			);
		}
	}
}