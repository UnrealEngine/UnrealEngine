// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class NavMeshToolsetTests : ModuleRules
{
	public NavMeshToolsetTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// UE 5.9 compat (MCP-7): selects the 5.9 side of this module's compat hunks (adaptive-navmesh API is UE6-only)
		PrivateDefinitions.Add("UE59_COMPAT=1");

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AIModule",
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"Engine",
				"NavigationSystem",
				"NavMeshToolset",
				"ToolsetRegistry",
				"UnrealEd",
			}
		);

		// The toolset module keeps every header private; these tests are its only consumer and
		// reach in directly, the same bridge PCGTests uses into PCG's Private.
		PrivateIncludePaths.Add(Path.Combine(GetModuleDirectory("NavMeshToolset"), "Private"));
	}
}
