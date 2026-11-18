// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MassCharactersTestSuite : ModuleRules
	{
		public MassCharactersTestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"AITestSuite",
					"MassCore",
					"MassEntity",
					"MassCommon",
					"MassLOD",
					"MassMovement",
					"MassNetwork",
					"MassRepresentation",
					"MassSpawner",
					"MassIrisReplication",
					"MassCharactersRuntime",
				}
			);
		}
	}
}
