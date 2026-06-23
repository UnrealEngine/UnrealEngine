// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PlayerInputDebuggerMessages : ModuleRules
{
	public PlayerInputDebuggerMessages(ReadOnlyTargetRules Target) : base(Target)
	{
		// Keep dependencies minimal: this module is linked into the standalone
		// PlayerInputDebugger program, which compiles without Engine.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"InputCore",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			});
	}
}
