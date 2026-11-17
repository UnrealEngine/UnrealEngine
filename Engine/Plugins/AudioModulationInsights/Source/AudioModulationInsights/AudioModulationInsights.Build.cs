// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioModulationInsights : ModuleRules
{
	public AudioModulationInsights(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AudioInsights",
				"Core",
				"CoreUObject",
			}
		);
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AudioMixerCore",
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
					"AudioExtensions",
					"AudioInsightsEditor",
					"Engine",
				}
			);
		}
	}
}
