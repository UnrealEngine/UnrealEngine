// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class InputToolset : ModuleRules
{
	public InputToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		// UE 5.9 compat (MCP-6): selects the 5.9 side of this module's compat hunks (Engine/Extras/UE59/ports/tools.md)
		PrivateDefinitions.Add("UE59_COMPAT=1");

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"AsyncFunctionResult",
				"CoreUObject",
				"Engine",
				"EnhancedInput",
				"InputCore",
				"ToolsetCore",
				"ToolsetRegistry",
			}
			);

		if (Target.bBuildEditor)
		{
			// UnrealEd: test-only, to drive a real PIE session in automation tests.
			PrivateDependencyModuleNames.Add("UnrealEd");
		}
	}
}
