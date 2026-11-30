// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// The glue of a minimal Unreal: connects windows, rendering and input.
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
