// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestGFPTests : ModuleRules
{
	public ModularTestGFPTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"ModularTestFramework",
			"ModularTestGFP",
			"ModularTestRunner",
			"ControlFlows",
		});
	}
}
