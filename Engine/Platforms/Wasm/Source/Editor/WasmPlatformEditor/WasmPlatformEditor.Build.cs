// Copyright Epic Games, Inc. All Rights Reserved.
// UE59 WEB-21: the Wasm platform's editor module. Loaded after engine init by WasmTargetPlatformControls (editor only, no
// link dependency from the target-platform module); holds the editor-side commands (Wasm.LaunchOn).

using UnrealBuildTool;

public class WasmPlatformEditor : ModuleRules
{
	public WasmPlatformEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "UnrealEd", "LauncherServices", "Projects", "TargetPlatform", "TargetDeviceServices" });
	}
}
