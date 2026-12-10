// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
			"StateStream",
		]);

		// Material names in the missing parameter collection error.
		PrivateDependencyModuleNames.Add("CoreUObject");
	}
}
