// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
