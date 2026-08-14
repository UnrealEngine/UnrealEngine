// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class GridSampleGrass : ModuleRules
{
	public GridSampleGrass(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Projects",
			"RenderCore",
			"RHI"
		});

		if (Target.bBuildEditor)
		{
			// GEditor's preview platform change delegate.
			PrivateDependencyModuleNames.Add("UnrealEd");
		}
		if (Target.Type != TargetType.Server)
		{
			PrivateDependencyModuleNames.Add("Renderer");
		}
	}
}
