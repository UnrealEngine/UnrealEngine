// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
