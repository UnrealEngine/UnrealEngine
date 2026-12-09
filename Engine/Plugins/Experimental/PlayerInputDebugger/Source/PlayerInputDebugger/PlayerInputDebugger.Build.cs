// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class PlayerInputDebugger : ModuleRules
{
	public PlayerInputDebugger(ReadOnlyTargetRules Target) : base(Target)
	{
		// Editor host for the shared debugger UI: nomad tab registration plus the
		// editor-only affordances (asset navigation, PIE device-mapping-policy
		// simulation controls, layout persistence).
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"EditorWidgets",
				"Engine",
				"PlayerInputDebuggerMessages",
				"PlayerInputDebuggerUI",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"UnrealEd",
				"WorkspaceMenuStructure",
			});
	}
}
