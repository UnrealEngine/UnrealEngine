// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// The game side of a minimal Unreal: what drives rendering.
public class EngineCore : ModuleRules
{
	public EngineCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
			"RHI",
			"RenderCore",
			"RenderScene",
		]);

		PrivateDependencyModuleNames.AddRange([
			"ImageCore",
			"TraceLog",
		]);
	}
}
