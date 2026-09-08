// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class AccumulationDOF : ModuleRules
{
	public AccumulationDOF(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateIncludePaths.AddRange(new string[] {
			Path.Combine(ModuleDirectory, "Private/Rendering"),
			Path.Combine(ModuleDirectory, "Private/Shaders"),
			Path.Combine(ModuleDirectory, "Private/Utils"),
		});

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"CinematicCamera",
				"Core",
				"Engine",
				"MovieRenderPipelineCore",
				"Slate",
				"SlateCore",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"ImageWriteQueue",
				"MovieRenderPipelineRenderPasses",
				"Projects",
				"RenderCore",
				"Renderer",
				"RHI",
			}
		);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("PropertyEditor");

			// The Accumulation DOF modifier node's details customization reuses the Movie Render Graph connected-pin lock helper.
			PrivateDependencyModuleNames.Add("MovieRenderPipelineEditor");
		}
	}
}
