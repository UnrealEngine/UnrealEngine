// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildTool;

// Without the AutoRTFM compiler this variant also builds for platforms that lack it, such as consoles.
[SupportedPlatforms(UnrealPlatformClass.All)]
public class VerseTestScriptCmdVMClientTarget : VerseTestScriptCmdVMTarget
{
	public VerseTestScriptCmdVMClientTarget(TargetInfo Target) : base(Target)
	{
		bUseAutoRTFMCompiler = false;

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			// The Verse VM requires Clang, even without the AutoRTFM compiler.
			WindowsPlatform.PreferredCompilers = [nameof(WindowsCompiler.Clang), nameof(WindowsCompiler.EpicClang)];
		}
	}
}
