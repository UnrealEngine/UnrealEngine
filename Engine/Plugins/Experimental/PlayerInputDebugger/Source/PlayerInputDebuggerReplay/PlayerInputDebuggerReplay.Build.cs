// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PlayerInputDebuggerReplay : ModuleRules
{
	public PlayerInputDebuggerReplay(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"Core",
				"CoreUObject",
				"Engine",
				"InputDevice",
				"Json",
				"Messaging",
				"MessagingCommon",
				"PlayerInputDebuggerMessages",
				"Slate",
				"SlateCore",
			});
	}
}
