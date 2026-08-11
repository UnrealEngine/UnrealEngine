// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PlatformWriteDebug : ModuleRules
{
	public PlatformWriteDebug(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"RenderCore",
			"PlatformWriteMonitor",
		});
	}
}
