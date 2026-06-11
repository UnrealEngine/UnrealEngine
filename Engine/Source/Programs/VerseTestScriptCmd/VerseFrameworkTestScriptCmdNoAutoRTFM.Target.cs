// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseFrameworkTestScriptCmdNoAutoRTFMTarget : VerseFrameworkTestScriptCmdTarget
{
	public VerseFrameworkTestScriptCmdNoAutoRTFMTarget(TargetInfo Target) : base(Target)
	{
		bUseAutoRTFMCompiler = false;
	}
}
