// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NavigationSystemEditorTests : ModuleRules
{
	public NavigationSystemEditorTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AIModule",
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"Engine",
				"NavigationSystem",
				"NavigationSystemEditor",
				"UnrealEd",
			}
		);

		if (Target.bCompileRecast)
		{
			PrivateDependencyModuleNames.Add("Navmesh");
		}
	}
}
