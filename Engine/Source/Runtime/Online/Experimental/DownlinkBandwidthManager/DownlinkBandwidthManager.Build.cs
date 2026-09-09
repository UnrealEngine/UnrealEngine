// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DownlinkBandwidthManager : ModuleRules
{
	public DownlinkBandwidthManager(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
		});

		PrivateDependencyModuleNames.AddRange(new string[] {
			"CoreUObject",
			"BandwidthDebugDelegates",
		});

		// BandwidthMeasurementToolFeature.h is required without linking its implementation
		PrivateIncludePathModuleNames.AddRange(new string[] {
			"DownlinkBandwidthMeasurementTool",
		});
	}
}
