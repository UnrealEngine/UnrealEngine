// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildTool;

// Without the AutoRTFM compiler this variant also builds for platforms that lack it, such as consoles.
[SupportedPlatforms(UnrealPlatformClass.All)]
public class VerseTestScriptCmdNoAutoRTFMTarget : VerseTestScriptCmdTarget
{
	public VerseTestScriptCmdNoAutoRTFMTarget(TargetInfo Target) : base(Target)
	{
		bUseAutoRTFMCompiler = false;
	}
}
