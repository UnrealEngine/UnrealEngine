// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
