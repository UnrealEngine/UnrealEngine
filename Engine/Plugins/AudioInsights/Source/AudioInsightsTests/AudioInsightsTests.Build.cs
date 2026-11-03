// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioInsightsTests : ModuleRules
{
	public AudioInsightsTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange
		(
			new string[]
			{
				"AudioInsights",
				"AudioInsightsEditor",
				"AudioMixerCore",
				"Core",
				"CoreUObject",
				"Engine",
				"TraceAnalysis",
				"TraceServices",
				"UnrealEd",
			}
		);
	}
}
