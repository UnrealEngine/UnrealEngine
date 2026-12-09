// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class DNA3Module : ModuleRules
	{
		public DNA3Module(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"AsyncFunctionResult",
					"RigLogicLib",
					"DNA3Lib"
				}
			);

			if (Target.bBuildEditor)
			{
				// The cook's build of an image goes through the derived data cache.
				PrivateDependencyModuleNames.Add("DerivedDataCache");
				PrivateIncludePathModuleNames.Add("TargetPlatform");
			}
		}
	}
}
