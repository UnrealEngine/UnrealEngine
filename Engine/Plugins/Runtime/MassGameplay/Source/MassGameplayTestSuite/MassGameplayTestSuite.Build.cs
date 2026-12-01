// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class MassGameplayTestSuite : ModuleRules
	{
		public MassGameplayTestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicIncludePaths.AddRange(
				new string[] {
				}
			);

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"AITestSuite",
					"MassCore",
					"MassEntity",
					"MassEntityTestSuite",
					"MassCommon",
					"MassLOD",
					"MassMovement",
					"MassRepresentation",
					"MassSpawner",
					"MassActors",
					"MassCharacterTrajectory",
					"PoseSearch",
				}
			);
		}
	}
}