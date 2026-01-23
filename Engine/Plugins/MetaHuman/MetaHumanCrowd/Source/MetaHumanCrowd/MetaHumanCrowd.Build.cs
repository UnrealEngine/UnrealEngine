// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.IO;
using UnrealBuildTool;

public class MetaHumanCrowd : ModuleRules
{
	public MetaHumanCrowd(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
	
		PublicDependencyModuleNames.AddRange(new string[]
		{ 
			"Core", 
			"CoreUObject", 
			"Engine",
			"ChaosOutfitAssetEngine",
			"HairStrandsCore",
			"MetaHumanCharacter",
			"MetaHumanCharacterPalette",
			"MetaHumanDefaultPipeline",
		});
	}
}
