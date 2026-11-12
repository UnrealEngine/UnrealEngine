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
				"RenderCore",
				"ToolsetRegistry",
				"ToolsetCore",
				// The recording tools' async result derives from UAsyncFunctionResult.
				"AsyncFunctionResult",
			}
		);

		// ImageWrapper and CinematicCamera are also used by the automation tests.
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ImageWrapper",
				"ImageCore",
				"CinematicCamera",
				"MediaToolsetVideo",
				"MovieSceneCapture",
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
					"LevelEditor",
					"UnrealEd",
				}
			);
		}
	}
}
