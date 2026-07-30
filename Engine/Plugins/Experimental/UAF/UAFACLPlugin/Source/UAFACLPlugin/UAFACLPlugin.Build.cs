// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class UAFACLPlugin : ModuleRules
	{
		public UAFACLPlugin(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"ACLPlugin",
					"Engine",
					"UAF",
				}
			);
		}
	}
}