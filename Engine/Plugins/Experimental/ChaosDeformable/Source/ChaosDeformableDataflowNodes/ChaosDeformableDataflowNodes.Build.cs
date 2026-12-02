// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ChaosDeformableDataflowNodes : ModuleRules
{
	public ChaosDeformableDataflowNodes(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"ChaosClothAssetDataflowNodes",
				"ChaosClothAssetEngine",
				"ChaosOutfitAssetEngine",
				"Core",
				// ... add other public dependencies that you statically link with here ...
			}
		);

		SetupModulePhysicsSupport(Target);
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetRegistry",
				"ChaosCaching",
				"ChaosClothAsset",
				"ChaosDeformable",
				"ChaosDeformableEngine",
				"ChaosFlesh",
				"ChaosFleshEngine",
				"ContentBrowser",
				"CoreUObject",
				"DataflowCore",
				"DataflowEditor",
				"DataflowEngine",
				"DataflowNodes",
				"Engine",
				"GeometryCache",
				"Slate",
				"SlateCore",
				"UnrealEd",
				// ... add private dependencies that you statically link with here ...
			}
		);
	}
}
