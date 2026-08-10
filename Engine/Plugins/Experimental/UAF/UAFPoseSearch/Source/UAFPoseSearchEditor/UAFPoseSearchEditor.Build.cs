// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class UAFPoseSearchEditor : ModuleRules
	{
		public UAFPoseSearchEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"PoseSearch",
					"UAF",
					"UAFAnimGraph",
					"UAFAnimNode",
					"UAFAnimNodeEditor",
					"UAFPoseSearch"
				}
			);
		}
	}
}
