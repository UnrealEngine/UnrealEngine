// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DownlinkBandwidthAllocator : ModuleRules
{
	public DownlinkBandwidthAllocator(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		PrivateDependencyModuleNames.AddRange(new string[] {
			"BandwidthDebugDelegates",
			"Core",
			"CoreUObject",
			"Engine",
		});

		// BandwidthMeasurementToolFeature.h is required without linking its implementation
		PrivateIncludePathModuleNames.AddRange(new string[] {
			"DownlinkBandwidthMeasurementTool",
		});
	}
}
