// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestScreenshotTests : ModuleRules
{
	public ModularTestScreenshotTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"ImageCore",
			"ModularTestFramework",
			"ModularTestScreenshot",
			"ModularTestScreenshotCompare",
		});
	}
}
