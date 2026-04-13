// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.IO;
using UnrealBuildTool;

public class MetaHumanCrowdEditor : ModuleRules
{
	public MetaHumanCrowdEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
	
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"AnimationBlueprintLibrary",
			"Core",
			"CoreUObject",
			"Engine",
			"ChaosClothAssetEngine",
			"ChaosOutfitAssetEngine",
			"DataflowEngine",
			"HairStrandsCore",
			"MeshDescription",
			"MeshBoneReduction",
			"MetaHumanCharacter",
			"MetaHumanCharacterEditor",
			"MetaHumanCharacterPalette",
			"MetaHumanCharacterPaletteEditor",
			"MetaHumanDefaultPipeline",
			"MetaHumanCrowd",
			"RHI",
			"RigLogicModule",
			"SkeletalMeshDescription",
			"SkeletalMeshModifiers",
			"SkeletalMeshUtilitiesCommon",
			"StaticMeshDescription",
			"DerivedDataCache",
		});
	}
}
