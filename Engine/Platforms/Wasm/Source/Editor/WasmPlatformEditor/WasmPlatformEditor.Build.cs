// Copyright Epic Games, Inc. All Rights Reserved.
// The Wasm platform's editor module. Loaded after engine init by WasmTargetPlatformControls (editor only, no
// link dependency from the target-platform module); holds the editor-side commands (Wasm.LaunchOn, Wasm.PlatformsMenu) and
// greys out Wasm in the Platforms menu for a content-only project (ITurnkeyPlatformAvailability).

using UnrealBuildTool;

public class WasmPlatformEditor : ModuleRules
{
	public WasmPlatformEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "UnrealEd", "LauncherServices", "Projects", "TargetPlatform", "TargetDeviceServices", "GameProjectGeneration", "ToolMenus", "Slate", "SlateCore" });
		// ITurnkeyPlatformAvailability (header only, registered as a modular feature) and ITurnkeySupportModule (Wasm.PlatformsMenu); WasmProjectRequirements.h (header only)
		PrivateIncludePathModuleNames.AddRange(new string[] { "TurnkeySupport", "WasmTargetPlatformControls" });
	}
}
