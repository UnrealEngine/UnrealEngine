// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ChaosClothAssetToolset : ModuleRules
{
	public ChaosClothAssetToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		// UE 5.9 compat (MCP-6): selects the 5.9 side of this module's compat hunks (Engine/Extras/UE59/ports/tools.md)
		PrivateDefinitions.Add("UE59_COMPAT=1");

		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;

		PublicDependencyModuleNames.Add("Core");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ChaosClothAssetEditor",          // FLegacyClothingConverter
			"ChaosClothAssetEngine",          // UChaosClothAssetBase, UChaosClothAssetSKMClothingAsset
			"ClothingSystemEditorInterface",  // FClothingSystemEditorInterfaceModule, UClothingAssetFactoryBase, FScopedSkeletalMeshPostEditChange
			"ClothingSystemRuntimeCommon",    // UClothingAssetCommon
			"ClothingSystemRuntimeInterface", // UClothingAssetBase
			"CoreUObject",
			"Engine",
			"SkeletalMeshEditor",
			"ToolsetRegistry",
			"ToolsetRegistryEditor",
			"UnrealEd",                       // FScopedTransaction
		});
	}
}
