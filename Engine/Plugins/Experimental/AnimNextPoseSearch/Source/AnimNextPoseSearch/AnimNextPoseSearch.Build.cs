// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class AnimNextPoseSearch : ModuleRules
	{
		public AnimNextPoseSearch(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"AnimNext",
					"AnimNextAnimGraph",
					"ControlRig",
					"Core",
					"CoreUObject",
					"Engine",
					"PoseSearch",
					"RigVM"
				}
			);
		}
	}
}