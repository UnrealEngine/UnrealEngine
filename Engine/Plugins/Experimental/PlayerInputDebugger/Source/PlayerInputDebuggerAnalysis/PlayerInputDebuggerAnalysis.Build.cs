// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class PlayerInputDebuggerAnalysis : ModuleRules
{
	public PlayerInputDebuggerAnalysis(ReadOnlyTargetRules Target) : base(Target)
	{
		// Pure functions over captured event records, shared by the editor
		// scripting library and the headless programs. Must stay free of Engine
		// and of PlayerInputDebuggerUI's model so offline analysis needs no session.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"InputCore",
				"Json",
				"JsonUtilities",
				"PlayerInputDebuggerMessages",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"SlateCore",
			});
	}
}
