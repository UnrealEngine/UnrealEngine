// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MovieSceneMixedControlRig : ModuleRules
	{
		public MovieSceneMixedControlRig(ReadOnlyTargetRules Target) : base(Target)
		{
			// The public node header exports types deriving from UE::UAF::FUAFAnimNodeDesc and holds a
			// control rig and its anim op by value, so anything including it needs these include paths too.
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"ControlRig",
					"MovieSceneAnimMixer",
					"UAF",
					"UAFAnimNode",
					"UAFControlRig"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"DeveloperSettings",
					"MovieScene",
					"MovieSceneTracks",
					"AnimGraphRuntime",
					"RigVM",
					"AnimationCore",
					"UAFAnimGraph"
				}
			);
		}
	}
}