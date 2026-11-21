// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ChaosDeformableBaseTools : ModuleRules
{
	public ChaosDeformableBaseTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"ChaosDeformableBaseEngine",
				"ClothingSystemEditorInterface",
				"ClothingSystemRuntimeInterface",
				"UnrealEd"  // For the thumbnail renderer base
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"PropertyEditor",
				"Slate",
				"SlateCore"
			}
		);
	}
}
