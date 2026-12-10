// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
