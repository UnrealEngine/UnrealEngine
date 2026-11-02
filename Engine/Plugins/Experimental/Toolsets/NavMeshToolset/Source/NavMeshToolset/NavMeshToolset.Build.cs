// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NavMeshToolset : ModuleRules
{
	public NavMeshToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// UE 5.9 compat (MCP-7): selects the 5.9 side of this module's compat hunks (adaptive-navmesh API is UE6-only)
		PrivateDefinitions.Add("UE59_COMPAT=1");

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AIModule",
				"CoreUObject",
				"Engine",
				"NavigationSystem",
				"ToolsetRegistry",
			}
		);

		// The tile and poly code consumes WITH_RECAST-only APIs. Targets with
		// bCompileRecast=false compile every implementation file down to no-recast stubs (the
		// tools raise a script error and the module never registers the toolset).
		if (Target.bCompileRecast)
		{
			PrivateDependencyModuleNames.Add("Navmesh");
		}
	}
}
