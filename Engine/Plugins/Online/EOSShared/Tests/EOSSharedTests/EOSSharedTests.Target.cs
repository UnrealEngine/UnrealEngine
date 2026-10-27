// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EOSSharedTestsTarget : TestTargetRules
{
	public EOSSharedTestsTarget(TargetInfo Target) : base(Target)
	{
		bForceEnableExceptions = true;
		EnablePlugins.Add("EOSShared");
	}
}
