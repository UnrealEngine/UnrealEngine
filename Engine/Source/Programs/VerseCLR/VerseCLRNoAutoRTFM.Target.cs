// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseCLRNoAutoRTFMTarget : VerseCLRTarget
{
	public VerseCLRNoAutoRTFMTarget(TargetInfo Target) : base(Target)
	{
		bUseAutoRTFMCompiler = false;
	}
}
