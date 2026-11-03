// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.3): the Wasm RHI loader (Private/WasmDynamicRHI.cpp) creates the WebGPU RHI.

using UnrealBuildTool;

public class RHI_Wasm : RHI
{
	public RHI_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		if (Target.Type != TargetType.Server)
		{
			DynamicallyLoadedModuleNames.Add("WebGPURHI");
		}
	}
}
