// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.7): the Wasm target platform (merges the settings and controls modules).

using UnrealBuildTool;

public class WasmTargetPlatform : ModuleRules
{
	public WasmTargetPlatform(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "TargetPlatform", "DesktopPlatform", "WasmTargetPlatformSettings", "WasmTargetPlatformControls" });
		// UE59 WEB-21: UWasmTargetSettings (the project settings section every web option lives in); the editor shows it under
		// Project Settings > Platforms > Wasm (Settings module, editor builds only)
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject" });
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("Settings");
		}
	}
}
