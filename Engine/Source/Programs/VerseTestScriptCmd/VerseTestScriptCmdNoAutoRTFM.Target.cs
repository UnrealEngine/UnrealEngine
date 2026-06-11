// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildTool;

public class VerseTestScriptCmdNoAutoRTFMTarget : VerseTestScriptCmdTarget
{
	public VerseTestScriptCmdNoAutoRTFMTarget(TargetInfo Target) : base(Target)
	{
		bUseAutoRTFMCompiler = false;
	}
}
