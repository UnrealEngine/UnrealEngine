// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class RL5Module : ModuleRules
	{
		public RL5Module(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"DeveloperSettings",
					"RigLogicLib",
					"DNA3Lib",
					"DNA3Module",
					"RL5Lib"
				}
			);

			if (Target.bBuildEditor)
			{
				PrivateIncludePathModuleNames.Add("TargetPlatform");
				PrivateDependencyModuleNames.Add("TargetPlatform");
			}
		}
	}
}
