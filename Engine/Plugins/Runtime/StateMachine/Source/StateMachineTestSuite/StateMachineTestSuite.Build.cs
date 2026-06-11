// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class StateMachineTestSuite : ModuleRules
{
	public StateMachineTestSuite(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com", VerseScope.InternalAPI);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		bAllowUETypesInNamespaces = true;
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"VerseNative",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"Solaris",
				"SolarisLoadCompiler",
				"uLangCore",
				"Verse",
				"VerseEngine",
				"VersePrint",
				"VerseSimulation",
				"VerseSimulationMetadata",
				"VerseStateMachine",
				"StateMachinePatterns",
			}
			);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AITestSuite",
				});
		}
	}
}
