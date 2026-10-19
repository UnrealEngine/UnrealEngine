// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestToolset : ModuleRules
{
	public ModularTestToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			[
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"Engine",
				"UnrealEd",
				"ToolsetRegistry",
				"ModularTestFramework",
				"ModularTestRunner",
				"Projects"
			]
		);
	}
}
