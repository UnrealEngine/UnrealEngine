// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class ModularTestRunnerUITests : ModuleRules
{
	public ModularTestRunnerUITests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ApplicationCore",
			"Core",
			"CoreUObject",
			"Engine",
			"Slate",
			"SlateCore",
			"InputCore",
			"AutomationTest",
			"Projects",
			"ModularTestFramework",
			"ModularTestResolver",
			"ModularTestRunner",
			"ModularTestRunnerUI",
			"ModularTestToolset",
			"ToolsetRegistry",
		});

		// White-box: these tests construct the runner window through its private header.
		PrivateIncludePaths.Add(Path.Combine(GetModuleDirectory("ModularTestRunnerUI"), "Private"));
		PrivateIncludePaths.Add(Path.Combine(GetModuleDirectory("ModularTestToolset"), "Private"));
	}
}
