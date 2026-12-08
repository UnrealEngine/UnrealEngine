// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// The render side's types for scene content: what the game side fills in and the renderer draws.
public class RenderScene : ModuleRules
{
	public RenderScene(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange([
			"Core",
			"RHI",
			"RenderCore",
			"RenderAssets",
		]);

		// Material names in the missing parameter collection error.
		PrivateDependencyModuleNames.Add("CoreUObject");
	}
}
