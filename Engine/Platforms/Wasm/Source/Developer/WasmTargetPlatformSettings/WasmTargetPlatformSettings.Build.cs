// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.7): the Wasm target platform's settings (shader formats, cook settings), modelled on
// Developer/Linux/LinuxTargetPlatformSettings.

using UnrealBuildTool;

public class WasmTargetPlatformSettings : ModuleRules
{
	public WasmTargetPlatformSettings(ReadOnlyTargetRules Target) : base(Target)
	{
		ShortName = "WasmTPSet";
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "TargetPlatform", "DesktopPlatform", "Projects" });
		// WasmPlatformProperties.h only (Core's Wasm folder joins Core's include paths for Wasm builds alone)
		PrivateIncludePaths.Add(System.IO.Path.Combine(EngineDirectory, "Platforms", "Wasm", "Source", "Runtime", "Core", "Public"));
		if (Target.bCompileAgainstEngine)
		{
			PublicIncludePathModuleNames.Add("Engine");
			PrivateDependencyModuleNames.Add("Engine");
		}
	}
}
