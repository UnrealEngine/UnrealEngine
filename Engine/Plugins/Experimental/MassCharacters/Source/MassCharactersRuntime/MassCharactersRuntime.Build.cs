// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MassCharactersRuntime : ModuleRules
{
	public MassCharactersRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Engine",
				"GameFeatures",
				"NetCore",
				"MassCore",
				"MassEntity",
				"MassActors",
				"MassCommon",
				"MassLOD",
				"MassNetwork",
				"MassReplication",
				"MassSimulation",
				"MassSpawner",
				"MassRepresentation",
				"MassMovement",
				"ModularGameplay",
				"WorldConditions",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimToTexture",
				"CoreUObject",
				"Chooser",
				"DataRegistry",
				"Engine",
				"Projects",
			}
		);
		
		SetupIrisSupport(Target);
	}
}
