// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ChaosOutfitAssetDataflowNodes : ModuleRules
{
	public ChaosOutfitAssetDataflowNodes(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Chaos",
				"ChaosClothAsset",
				"ChaosClothAssetEngine",
				"ChaosOutfitAssetEngine",
				"DataflowCore",
				"DataflowNodes",
				"Engine",
				"GeometryCore",
				"MeshConversion",
				"MeshDescription",
				"MeshResizingCore",
				"SkeletalMeshDescription",
				"SkeletalMeshUtilitiesCommon",
			}
		);
	}
}
