// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PlayerInputDebuggerUI : ModuleRules
{
	public PlayerInputDebuggerUI(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module is shared between the editor and the standalone
		// PlayerInputDebugger program, so it must not depend on Engine or
		// editor modules. All game/engine state arrives as
		// PlayerInputDebuggerMessages structs over the message bus.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"InputCore",
				"MessagingCommon",
				"PlayerInputDebuggerMessages",
				"Slate",
				"SlateCore",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				// DesktopPlatform + TargetDeviceServices drive the Add Device
				// dropdown (devkit discovery and platform icon lookup). Both are
				// Developer modules, present in the editor and the program.
				"DesktopPlatform",
				"Messaging",
				"Projects",
				"TargetDeviceServices",
			});
	}
}
