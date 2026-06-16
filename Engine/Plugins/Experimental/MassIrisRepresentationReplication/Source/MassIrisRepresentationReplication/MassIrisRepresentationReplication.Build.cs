// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MassIrisRepresentationReplication : ModuleRules
	{
		public MassIrisRepresentationReplication(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"MassCore",
					"MassEntity",
					"MassCommon",
					"MassNetwork",
					"MassIrisReplication",
				}
			);

			// No MassReplication dependency: actor-binding writes route through
			// UMassNetClientSubsystem -> UMassNetworkSubsystem. UMassAgentSubsystem subscribes
			// to the coordinator's delegates regardless of which provider fired the bind.
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"NetCore",
					"IrisCore",
					"MassLOD",
					"MassMovement",
					"MassRepresentation",
					"MassActors",
					"MassSpawner",
					"MassSimulation",
				}
			);

			SetupIrisSupport(Target);
		}
	}
}
