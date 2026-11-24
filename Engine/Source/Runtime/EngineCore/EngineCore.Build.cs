// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// The top module of a minimal Unreal: what a renderer needs that RHI and RenderCore do not provide.
public class EngineCore : ModuleRules
{
	public EngineCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange([
			"Core",
			"RHI",
			"RenderCore",
		]);
	}
}
