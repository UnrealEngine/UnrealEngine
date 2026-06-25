// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestTemplate : ModuleRules
{
	public ModularTestTemplate(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			[
				"Core",
				"Projects",
				"UnrealEd",
				"Json",
				"ModularTestFramework"
			]
		);
	}
}
