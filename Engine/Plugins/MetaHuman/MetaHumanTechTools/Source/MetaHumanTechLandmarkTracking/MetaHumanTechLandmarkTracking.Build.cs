// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MetaHumanTechLandmarkTracking : ModuleRules
{
	public MetaHumanTechLandmarkTracking(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"Slate",
			"SlateCore",
			"InputCore",
			"MetaHumanTechEditState",
			"MetaHumanCoreTech",
			"NNE",
			"MetaHumanPipelineCore",
			"MetaHumanImageViewer"
		});
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Projects",
			"Json",
			"RHI",
			"RenderCore",
			"GeometryCore"
		});
	}
}
