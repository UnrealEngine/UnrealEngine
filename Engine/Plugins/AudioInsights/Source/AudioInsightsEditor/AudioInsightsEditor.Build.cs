// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioInsightsEditor : ModuleRules
{
	public AudioInsightsEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange
		(
			new string[]
			{
				"AudioInsights",
				"AudioMixerCore",
				"Core",
				"EditorSubsystem",
			}
		);	
		
		PrivateDependencyModuleNames.AddRange
		(
			new string[]
			{
				"AsyncFunctionResult",
				"AudioMixer",
				"AudioWidgets",
				"AudioWidgetsCore",
				"CoreUObject",
				"DeveloperSettings",
				"Engine",
				"InputCore",
				"OutputLog",
				"Projects",
				"SignalProcessing",
				"Slate",
				"SlateCore",
				"TraceAnalysis",
				"TraceLog",
				"UnrealEd",
				"WorkspaceMenuStructure",
			}
		);
	}
}
