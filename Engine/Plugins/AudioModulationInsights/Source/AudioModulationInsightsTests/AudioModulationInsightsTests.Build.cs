// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioModulationInsightsTests : ModuleRules
{
	public AudioModulationInsightsTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange
		(
			new string[]
			{
				"AudioInsights",
				"AudioInsightsEditor",
				"AudioMixerCore",
				"AudioModulationInsights",
				"Core",
				"CoreUObject",
				"Engine",
				"Slate",
				"TraceAnalysis",
				"UnrealEd",
			}
		);
	}
}
