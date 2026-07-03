// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MassIrisReplicationTestSuite : ModuleRules
	{
		public MassIrisReplicationTestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"AITestSuite",
					"MassCore",
					"MassEntity",
					"MassCommon",
					"MassEntityTestSuite",
					"MassIrisReplication",
				}
			);

			if (Target.bBuildEditor || Target.bCompileAgainstEditor)
			{
				PrivateIncludePathModuleNames.AddRange([
					"UnrealEd",
				]);
			}
		}
	}
}
