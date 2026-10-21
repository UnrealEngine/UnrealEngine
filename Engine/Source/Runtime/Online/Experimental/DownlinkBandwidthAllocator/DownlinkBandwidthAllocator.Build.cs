// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DownlinkBandwidthAllocator : ModuleRules
{
	public DownlinkBandwidthAllocator(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		PrivateDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"DownlinkBandwidthManager", // Stage 1 migration needed, will be removed later: see UE-383757
			"Engine",
		});
	}
}
