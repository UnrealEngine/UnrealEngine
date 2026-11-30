// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// The assets that game and render code share: textures and what streams them.
public class RenderAssets : ModuleRules
{
	public RenderAssets(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
			"RHI",
			"RenderCore",
			"RenderScene",
			"ImageCore",
		]);

		PrivateDependencyModuleNames.AddRange([
			"Json",
			"TraceLog",
		]);

		PrivateIncludePathModuleNames.AddRange([
			"ImageWrapper",
			"TargetPlatform",
			"TextureFormat",
		]);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("DerivedDataCache");
		}
	}
}
