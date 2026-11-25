// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MinimalLaunchTest : ModuleRules
{
	public MinimalLaunchTest(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange([
			"Core",
			"MainLoop",
			"RenderCore",
			"RHI",
		]);
	}
}
