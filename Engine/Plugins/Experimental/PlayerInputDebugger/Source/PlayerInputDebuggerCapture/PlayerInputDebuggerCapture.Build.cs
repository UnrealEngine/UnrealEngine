// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PlayerInputDebuggerCapture : ModuleRules
{
	public PlayerInputDebuggerCapture(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"CommonInput",
				"CommonUI",
				"Core",
				"CoreUObject",
				"Engine",
				"EnhancedInput",
				"GameplayTags",
				"InputCore",
				"Messaging",
				"MessagingCommon",
				"PlayerInputDebuggerMessages",
				"Slate",
				"SlateCore",
			});
	}
}
