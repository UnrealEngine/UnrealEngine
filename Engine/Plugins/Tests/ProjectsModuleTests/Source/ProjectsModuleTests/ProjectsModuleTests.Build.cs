// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ProjectsModuleTests : ModuleRules
{
	public ProjectsModuleTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"ModularTestFramework",
			"Projects",
			"Json",
		});
	}
}
