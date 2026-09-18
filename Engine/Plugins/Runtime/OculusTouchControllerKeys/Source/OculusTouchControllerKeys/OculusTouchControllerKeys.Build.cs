// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class OculusTouchControllerKeys : ModuleRules
	{
		public OculusTouchControllerKeys(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"InputCore",
				}
			);
		}
	}
}
