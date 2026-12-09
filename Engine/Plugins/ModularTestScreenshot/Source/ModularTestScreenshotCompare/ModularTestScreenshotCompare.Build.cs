// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
