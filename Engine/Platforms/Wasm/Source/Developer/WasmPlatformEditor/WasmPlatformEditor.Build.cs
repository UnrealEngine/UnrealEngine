// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WasmPlatformEditor : ModuleRules
{
	public WasmPlatformEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		BinariesSubFolder = "Wasm";

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"InputCore",
				"Engine",
				"Slate",
				"SlateCore",
				"EditorStyle",
				"EditorWidgets",
				"DesktopWidgets",
				"PropertyEditor",
				"SharedSettingsWidgets",
				"SourceControl",
				"TargetPlatform",
				"WasmTargetPlatformControls",
				// WITH_EDITOR only?
				"UnrealEd",
				"DesktopPlatform",
				"AudioSettingsEditor"
			}
		);

		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"Settings",
			}
		);
	}
}
