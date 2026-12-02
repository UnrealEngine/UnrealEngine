// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ChaosDeformableAnimationEditor : ModuleRules
{
	public ChaosDeformableAnimationEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimGraph",
				"ChaosDeformableAnimation",
				"Core",
				"CoreUObject",
				"Engine",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetTools",
				"BlueprintGraph",
				"ChaosDeformable",
				"ChaosDeformableEngine",
				"Json",
				"UnrealEd",
			}
			);
	}
}
