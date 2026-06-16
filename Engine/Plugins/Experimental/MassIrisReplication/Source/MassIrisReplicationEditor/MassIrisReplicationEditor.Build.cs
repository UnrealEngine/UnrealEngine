// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MassIrisReplicationEditor : ModuleRules
	{
		public MassIrisReplicationEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"IrisCore",
					"MassIrisReplication",
				}
			);

			SetupIrisSupport(Target);
		}
	}
}
