// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildTool;

public class VerseTestScriptCmdVMOppositeSetTarget : VerseTestScriptCmdVMTarget
{
	public VerseTestScriptCmdVMOppositeSetTarget(TargetInfo Target) : base(Target)
	{
		// Use the opposite of what the default was set to so we get full coverage/comparison
		bUseCompactSetAsDefault = !bUseCompactSetAsDefault;
	}
}
