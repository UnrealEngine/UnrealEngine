// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioWidgetToolkit : ModuleRules
{
	public AudioWidgetToolkit(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange
		(
			new string[]
			{
				"AudioWidgetToolkitCore",
				"Core",
				"UMG"
			}
		);

		PrivateDependencyModuleNames.AddRange
		(
			new string[]
			{
				"AudioMixer",
				"AudioMixerCore",
				"CoreUObject",
				"Engine",
				"InputCore",
				"SignalProcessing",
				"Slate",
				"SlateCore",
				"TraceLog"
			}
		);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange
			(
				new string[]
				{
					"UnrealEd",
				}
			);
		}

		AutoRTFM.DefaultMode = AutoRTFMMode.Uninstrumented;
	}
}
