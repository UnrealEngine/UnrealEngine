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
				"DisplayClusterModularFeaturesEditor",
				"DisplayClusterOperator",
				"DisplayClusterProjection",
				"DisplayClusterScenePreview",
				"AsyncFunctionResult",
				"MediaAssets",
				"MediaIOCore",
				"AssetTools",
				"Core",
				"CoreUObject",
				"EditorSubsystem",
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
