// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P2.2, Appendix A): the WebGPU RHI. Builds for Win64 (on Dawn, run with -PlatformRHI=Wasm)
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
