// Copyright Epic Games, Inc. All Rights Reserved.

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
