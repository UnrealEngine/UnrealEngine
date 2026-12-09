// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
