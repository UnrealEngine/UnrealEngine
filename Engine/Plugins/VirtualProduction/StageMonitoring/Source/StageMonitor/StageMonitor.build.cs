// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class StageMonitor : ModuleRules
{
	public StageMonitor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"Engine",
				"StageDataCore",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"GameplayTags",
				"Json",
				"JsonUtilities",
				"Serialization",
				"StageMonitorCommon",
				"VPRoles",
				"VPUtilities",
				
			}
		);
	}
}
