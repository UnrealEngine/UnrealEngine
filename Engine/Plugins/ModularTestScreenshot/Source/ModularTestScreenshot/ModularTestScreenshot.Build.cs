// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestScreenshot : ModuleRules
{
	public ModularTestScreenshot(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"ModularTestFramework",
		});

		// Capture must reach worker processes, so nothing editor-only belongs here.
		PrivateDependencyModuleNames.Add("ImageCore");
	}
}
