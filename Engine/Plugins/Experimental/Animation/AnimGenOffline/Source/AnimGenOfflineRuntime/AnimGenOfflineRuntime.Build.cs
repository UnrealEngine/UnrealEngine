// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AnimGenOfflineRuntime : ModuleRules
{
	public AnimGenOfflineRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"CineCameraRigs",
				"MovieSceneAnimMixer",
				"UAFAnimGraph",
				"UAFAnimNode",
				"UAF",
				"IKRig",
				"MovieSceneTracks",
				"MovieScene",
				"UniversalObjectLocator"
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Engine",
				"SlateCore",
				"LevelSequence"
			}
			);

	}
}
