// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NavCorridorTests : ModuleRules
{
	public NavCorridorTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"NavCorridor",
				"NavigationSystem",
				"UnrealEd",
			}
		);

		if (Target.bCompileRecast)
		{
			PrivateDependencyModuleNames.Add("Navmesh");
		}
	}
}
