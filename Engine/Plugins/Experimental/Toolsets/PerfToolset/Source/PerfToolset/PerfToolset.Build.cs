// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PerfToolset : ModuleRules
{
	public PerfToolset(ReadOnlyTargetRules Target) : base(Target)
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
				"AsyncFunctionResult",
				"CoreUObject",
				"CSVUtils",
				"Engine",
				"Json",
				"Projects",
				"RHI",
				"RenderCore",
				"ToolsetRegistry",
			}
			);

		if (Target.bBuildEditor)
		{
			// UnrealEd: only needed to work around EDA focus stealing during perf capture
			PrivateDependencyModuleNames.Add("UnrealEd");
		}
	}
}
