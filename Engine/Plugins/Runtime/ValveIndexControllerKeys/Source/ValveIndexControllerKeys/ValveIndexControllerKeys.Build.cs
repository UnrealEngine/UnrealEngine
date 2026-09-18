// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class ValveIndexControllerKeys : ModuleRules
	{
		public ValveIndexControllerKeys(ReadOnlyTargetRules Target) : base(Target)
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
