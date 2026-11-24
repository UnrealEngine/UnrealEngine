// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DisplayClusterTimeManagement : ModuleRules
{
	public DisplayClusterTimeManagement(ReadOnlyTargetRules ROTargetRules) : base(ROTargetRules)
	{
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"DisplayClusterConfiguration",
				"Engine",
			});

		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"DisplayCluster",
			});
	}
}
