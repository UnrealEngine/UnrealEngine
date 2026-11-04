// Copyright Epic Games, Inc. All Rights Reserved.
// The Wasm RHI loader (Private/WasmDynamicRHI.cpp) creates the WebGPU RHI.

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
