// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class MassCrowdTestSuite : ModuleRules
	{
		public MassCrowdTestSuite(ReadOnlyTargetRules Target) : base(Target)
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
					"MassLOD",
					"MassActors",
					"MassSpawner",
					"MassRepresentation",
					"MassCrowd",
				}
			);
		}
	}
}
