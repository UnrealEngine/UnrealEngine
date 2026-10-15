// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MassAIDebug : ModuleRules
	{
		public MassAIDebug(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"InputCore",
					"MassCore",
					"MassEntity",
					"NavigationSystem",
					"StateTreeModule",
					"MassGameplayDebug",
					"MassActors",
					"MassAIBehavior",
					"MassCommon",
					"MassMovement",
					"MassNavigation",
					"MassNavMeshNavigation",
					"MassZoneGraphNavigation",
					"MassAIReplication",
					"MassSmartObjects",
					"MassSpawner",
					"MassSimulation",
					"MassRepresentation",
					"MassSignals",
					"MassLOD",
					"MassSmartObjects",
					"SmartObjectsModule",
				}
			);

			if (Target.bBuildEditor == true)
			{
				PublicDependencyModuleNames.Add("MassEntityEditor");
			}

			// MassAdaptiveNavigationAgents binds FGameplayDebuggerCategory_AdaptiveNavigation::OnGatherAgentLocations, which AIModule declares,
			// under WITH_GAMEPLAY_DEBUGGER; SetupGameplayDebuggerSupport defines that macro from the same flag.
			if (Target.bUseGameplayDebugger)
			{
				PrivateDependencyModuleNames.Add("AIModule");
			}

			SetupGameplayDebuggerSupport(Target);
		}
	}
}
