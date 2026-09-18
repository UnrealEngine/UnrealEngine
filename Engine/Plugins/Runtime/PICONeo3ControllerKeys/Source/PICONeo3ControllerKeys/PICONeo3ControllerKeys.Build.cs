// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class PICONeo3ControllerKeys : ModuleRules
	{
		public PICONeo3ControllerKeys(ReadOnlyTargetRules Target) : base(Target)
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
