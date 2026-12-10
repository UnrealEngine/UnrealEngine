// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
