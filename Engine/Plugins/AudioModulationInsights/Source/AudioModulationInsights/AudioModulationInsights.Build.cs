// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioModulationInsights : ModuleRules
{
	public AudioModulationInsights(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
		);
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AudioInsights",
				"AudioMixerCore",
				"CoreUObject",
				"DeveloperSettings",
				"InputCore",
				"Projects",
				"Slate",
				"SlateCore",
				"TraceAnalysis",
			}
		);

		if (Target.bCompileAgainstEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AudioInsightsEditor",
					"Engine",
				}
			);
		}
	}
}
