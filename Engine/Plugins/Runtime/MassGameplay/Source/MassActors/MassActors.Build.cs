// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MassActors : ModuleRules
	{
		public MassActors(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"MassCore",
					"MassEntity",
					"AIModule",
					"MassCommon",
					"MassNetwork",
					"MassMovement",
					"MassSpawner",
					"MassSimulation",
					"MassSignals",
					"NetCore",
				}
			);

			// @todo here only to support deprecated UMassAgentSubsystem.ReplicationSubsystem
			// property. To be removed past UE 5.9.
			PrivateDependencyModuleNames.Add("MassReplication");

			if (Target.bBuildEditor == true)
			{
				PrivateDependencyModuleNames.Add("EditorFramework");
				PrivateDependencyModuleNames.Add("UnrealEd");
			}
		}
	}
}
