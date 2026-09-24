// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioWidgetToolkitTests : ModuleRules
{
	public AudioWidgetToolkitTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange
		(
			new string[]
			{
				"AudioWidgetToolkitCore",
				"Core",
				"CoreUObject",
				"SignalProcessing",
				"SlateCore",
			}
		);

		AutoRTFM.DefaultMode = AutoRTFMMode.Uninstrumented;
	}
}
