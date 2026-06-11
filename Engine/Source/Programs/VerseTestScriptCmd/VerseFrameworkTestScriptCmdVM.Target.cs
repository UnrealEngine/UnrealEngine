// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseFrameworkTestScriptCmdVMTarget : VerseFrameworkTestScriptCmdTarget
{
	public VerseFrameworkTestScriptCmdVMTarget(TargetInfo Target) : base(Target)
	{
		// Use the new VM (= don't use the BPVM)
		bUseVerseBPVM = false;
		bUseAutoRTFMCompiler = true;

		// Force libpas to always log on an assert to better find issues.
		GlobalDefinitions.Add("PAS_LOG_VERBOSE=1");
	}
}
