// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestRunnerUI : ModuleRules
{
	public ModularTestRunnerUI(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
			"Engine",
			"Slate",
			"SlateCore",
			"UnrealEd",
			"InputCore",
			"ModularTestFramework",
			"ModularTestRunner",
			"WorkspaceMenuStructure",
			"Projects",
			"PropertyEditor",
			"ToolMenus",
			"ToolWidgets",
			"ApplicationCore"
		]);
	}
}
