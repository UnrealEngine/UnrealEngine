// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class PlayerInputDebuggerScripting : ModuleRules
{
	public PlayerInputDebuggerScripting(ReadOnlyTargetRules Target) : base(Target)
	{
		// Editor-only facade over PlayerInputDebuggerUI's model for Python and
		// editor Blueprints. Kept out of PlayerInputDebuggerUI so that module
		// stays free of Engine / editor dependencies for the standalone program.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"EditorSubsystem",
				"Engine",
				"InputCore",
				"PlayerInputDebuggerAnalysis",
				"PlayerInputDebuggerMessages",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"Json",
				"JsonUtilities",
				"PlayerInputDebuggerReplay",
				"PlayerInputDebuggerUI",
				"SlateCore",
				"UnrealEd",
			});
	}
}
