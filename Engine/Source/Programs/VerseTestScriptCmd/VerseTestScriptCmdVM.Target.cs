// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildTool;

public class VerseTestScriptCmdVMTarget : VerseTestScriptCmdTarget
{
	public VerseTestScriptCmdVMTarget(TargetInfo Target) : base(Target)
	{
		// Use the new VM (= don't use the BPVM)
		bUseVerseBPVM = false;
		bUseAutoRTFMCompiler = true;
		AutoRTFM.EnableModuleDefaults = true;

		bEnableTrace = true;

		// Force libpas to always log on an assert to better find issues.
		GlobalDefinitions.Add("PAS_LOG_VERBOSE=1");
	}
}
