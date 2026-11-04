// Copyright Epic Games, Inc. All Rights Reserved.
// Main() for Wasm (Private/LaunchWasm.cpp).

using UnrealBuildTool;

public class Launch_Wasm : Launch
{
	public Launch_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		// P5.5: the browser's audio device (BaseWasmEngine.ini [Audio] AudioMixerModuleName)
		if (Target.Type != TargetType.Server)
		{
			DynamicallyLoadedModuleNames.Add("AudioMixerWebAudio");
			// The page bridge (Engine/Platforms/Wasm/Source/Runtime/WasmPage)
			PrivateDependencyModuleNames.Add("WasmPage");
		}
	}
}
