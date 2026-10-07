// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestScreenshotCompare : ModuleRules
{
	public ModularTestScreenshotCompare(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
		});

		// ScreenShotComparisonTools reaches DesktopPlatform, which is why comparison is a separate editor module.
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AutomationMessages",
			"ScreenShotComparisonTools",
		});
	}
}
