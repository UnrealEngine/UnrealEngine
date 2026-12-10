// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
