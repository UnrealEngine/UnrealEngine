// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DataflowSkeletonNodes : ModuleRules
{
	public DataflowSkeletonNodes(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"DataflowCore",
			"DataflowEngine",
			// CombineSkeletons reads an FDataflowMedialSkeleton input.
			"DataflowMedialSkeleton",
		});
	}
}
