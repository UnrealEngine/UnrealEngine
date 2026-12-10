// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// The page bridge: tells the page (Build/Web) how far loading is, when the game is ready and when the engine exits.
// Launch_Wasm links it into every Wasm game; it registers itself at engine init.
public class WasmPage : ModuleRules
{
	public WasmPage(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.Add("Core");
		PrivateDependencyModuleNames.AddRange(new string[] { "CoreUObject", "RHI" });

		// The pipeline ready rule reads the web RHI's count of pipelines made at draw time
		PrivateDependencyModuleNames.Add("WebRHI");
	}
}
