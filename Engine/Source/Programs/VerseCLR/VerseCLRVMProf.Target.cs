// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseCLRVMProfTarget : VerseCLRVMTarget
{
	public VerseCLRVMProfTarget(TargetInfo Target) : base(Target)
	{
		GlobalDefinitions.Add("WITH_VERSE_VM_SELF_PROFILER=1");
	}
}
