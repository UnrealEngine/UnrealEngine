// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseFrameworkTestScriptCmdTarget : VerseTestScriptCmdTarget
{
	public VerseFrameworkTestScriptCmdTarget(TargetInfo Target) : base(Target)
	{
		GlobalDefinitions.Add("VK_FRAMEWORK=1");
		GlobalDefinitions.Add("UE_VERSE_SIMULATION_OVERRIDES=1");
	}
}
