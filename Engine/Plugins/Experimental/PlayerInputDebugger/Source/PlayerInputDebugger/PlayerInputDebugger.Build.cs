// Copyright Epic Games, Inc. All Rights Reserved.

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
