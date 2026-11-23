// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class DisplayClusterTests : ModuleRules
{
	public DisplayClusterTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"DisplayCluster",
				"DisplayClusterConfiguration",
				"DisplayClusterConfigurator",
				"DisplayClusterLightCardEditor",
				"DisplayClusterLightCardExtender",
				"DisplayClusterMedia",
				"DisplayClusterOperator",
				"DisplayClusterProjection",
				"DisplayClusterScenePreview",
				"AsyncFunctionResult",
				"MediaAssets",
				"MediaIOCore",
				"Core",
				"CoreUObject",
				"Engine",
				"OpenColorIO",
				"SubobjectDataInterface",
				"UnrealEd",
				"UMG",
				"SlateCore"
			});
		
		OptimizeCode = CodeOptimization.Never;
		PCHUsage = PCHUsageMode.NoPCHs;
	}
}
