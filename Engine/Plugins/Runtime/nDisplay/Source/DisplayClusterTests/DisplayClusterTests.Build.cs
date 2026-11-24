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
				"DisplayClusterMonitorEditor",
				"DisplayClusterOperator",
				"DisplayClusterProjection",
				"DisplayClusterRemoteControlInterceptor",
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
				"BlueprintGraph",
				"UMG",
				"LevelEditor",
				"Slate",
				"SlateCore"
			});

		// DisplayClusterMultiUser is Win64-only (nDisplay.uplugin); its spec section compiles only there.
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PrivateDependencyModuleNames.Add("DisplayClusterMultiUser");
			PrivateDefinitions.Add("WITH_DISPLAYCLUSTER_MULTIUSER=1");
		}
		else
		{
			PrivateDefinitions.Add("WITH_DISPLAYCLUSTER_MULTIUSER=0");
		}
		
		OptimizeCode = CodeOptimization.Never;
		PCHUsage = PCHUsageMode.NoPCHs;
	}
}
