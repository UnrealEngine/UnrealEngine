// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SceneCaptureToolset : ModuleRules
{
	public SceneCaptureToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// Dependencies required by the shared internal capture types.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"ToolsetRegistry",
			}
		);

		// ImageWrapper and CinematicCamera are also used by the automation tests.
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ImageWrapper",
				"ImageCore",
				"CinematicCamera",
				"RenderCore",
				"RHI",
				"Renderer",
				"Slate",
				"SlateCore",
			}
		);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"EditorViewport",
					"UnrealEd",
				}
			);
		}
	}
}
