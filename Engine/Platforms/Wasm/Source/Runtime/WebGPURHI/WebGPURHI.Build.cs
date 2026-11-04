// Copyright Epic Games, Inc. All Rights Reserved.
// The WebGPU RHI. Builds for Win64 (on Dawn, run with -PlatformRHI=Wasm)
// and for Wasm (on the browser's WebGPU through emdawnwebgpu).

using UnrealBuildTool;

public class WebGPURHI : ModuleRules
{
	public WebGPURHI(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"RHI",
			"RenderCore",
			"RHICore",
			"WebGPU",
		});
		PublicDependencyModuleNames.Add("RHI");
	}
}
