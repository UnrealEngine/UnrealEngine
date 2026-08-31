// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseRuntimeTestsVMConstInitTarget : VerseRuntimeTestsVMTarget
{
	public VerseRuntimeTestsVMConstInitTarget(TargetInfo Target) : base(Target)
	{
		bEnableConstInitUObject = true;
	}
}
