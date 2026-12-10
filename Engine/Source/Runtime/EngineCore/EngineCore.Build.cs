// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// The glue of a minimal Unreal: connects windows, rendering and input.
public class EngineCore : ModuleRules
{
	public EngineCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
			"RHI",
			"RenderCore",
			"RenderAssets",
		]);

		PrivateDependencyModuleNames.Add("ApplicationCore");

		PrivateIncludePathModuleNames.AddRange(["TargetPlatform", "SynthBenchmark"]);
		DynamicallyLoadedModuleNames.Add("SynthBenchmark");
	}
}
