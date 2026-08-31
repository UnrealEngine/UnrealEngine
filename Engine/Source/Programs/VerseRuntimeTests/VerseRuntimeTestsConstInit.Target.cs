// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using EpicGames.Core;

public class VerseRuntimeTestsConstInitTarget : VerseRuntimeTestsTarget
{
	public VerseRuntimeTestsConstInitTarget(TargetInfo Target) : base(Target)
	{
		bEnableConstInitUObject = true;
	}
}
