// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseCLRVMProfTarget : VerseCLRVMTarget
{
	public VerseCLRVMProfTarget(TargetInfo Target) : base(Target)
	{
		GlobalDefinitions.Add("WITH_VERSE_VM_SELF_PROFILER=1");
	}
}
