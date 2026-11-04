// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class CadenceModularTests : ModuleRules
	{
		public CadenceModularTests(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Cadence",
					"Core",
					"CoreUObject",
					"Engine",
					"ModularTestFramework",
				}
			);
		}
	}
}
