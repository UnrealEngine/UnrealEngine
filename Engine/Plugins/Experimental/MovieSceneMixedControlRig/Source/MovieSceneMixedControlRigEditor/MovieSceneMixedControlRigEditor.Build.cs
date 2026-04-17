// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MovieSceneMixedControlRigEditor : ModuleRules
	{
		public MovieSceneMixedControlRigEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"MovieScene",
					"MovieSceneTools",
					"MovieSceneAnimMixer",
					"ControlRig"
				}
			);
		}
	}
}
