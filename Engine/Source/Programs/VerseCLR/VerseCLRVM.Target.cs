// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseCLRVMTarget : VerseCLRTarget
{
	public VerseCLRVMTarget(TargetInfo Target) : base(Target)
	{
		// Use the new VM (= don't use the BPVM)
		bUseVerseBPVM = false;
		bUseAutoRTFMCompiler = true;
		AutoRTFM.EnableModuleDefaults = true;

		// Force libpas to always log on an assert to better find issues.
		GlobalDefinitions.Add("PAS_LOG_VERBOSE=1");
	}
}
