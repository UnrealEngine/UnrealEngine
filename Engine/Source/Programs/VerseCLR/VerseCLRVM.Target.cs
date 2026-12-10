// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
