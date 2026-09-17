// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioWidgetToolkitCore : ModuleRules
{
	public AudioWidgetToolkitCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange
		(
			new string[]
			{
				"Core",
				"CoreUObject",
				"SignalProcessing",
				"Slate",
				"SlateCore",
			}
		);

		PrivateDependencyModuleNames.AddRange
		(
			new string[]
			{
				"AppFramework",
				"InputCore",
			}
		);

		AutoRTFM.DefaultMode = AutoRTFMMode.Uninstrumented;
	}
}
