// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioModulationInsightsEditor : ModuleRules
{
	public AudioModulationInsightsEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange
		(
			new string[]
			{
				"AudioInsights",
				"AudioInsightsEditor",
				"AudioModulationInsights",
				"Core",
				"CoreUObject",
				"Engine",
			}
		);
	}
}
