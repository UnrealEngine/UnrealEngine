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
				"MassReplication",
				"MassIrisReplication",
				"MassSimulation",
				"MassSpawner",
				"MassNetwork",
				"MassRepresentation",
				"MassMovement",
				"ModularGameplay",
				"WorldConditions",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimationCore",
				"AnimToTexture",
				"CoreUObject",
				"Chooser",
				"DataRegistry",
				"Projects",
				"RenderCore",
			}
		);
		
		SetupIrisSupport(Target);
	}
}
