// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PlatformWriteMonitor : ModuleRules
{
	public PlatformWriteMonitor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
		});

		if (Target.Configuration != UnrealTargetConfiguration.Shipping && Target.Type != TargetType.Program)
		{
			DynamicallyLoadedModuleNames.Add("PlatformWriteDebug");
		}
	}
}
