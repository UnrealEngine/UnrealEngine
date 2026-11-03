// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.3): main() for Wasm (Private/LaunchWasm.cpp).

using UnrealBuildTool;

public class Launch_Wasm : Launch
{
	public Launch_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		// P5.5: the browser's audio device (BaseWasmEngine.ini [Audio] AudioMixerModuleName)
		if (Target.Type != TargetType.Server)
		{
			DynamicallyLoadedModuleNames.Add("AudioMixerWebAudio");
			// UE 5.9 WEB-9 (page): the page bridge (Engine/Platforms/Wasm/Source/Runtime/WasmPage)
			PrivateDependencyModuleNames.Add("WasmPage");
		}
	}
}
