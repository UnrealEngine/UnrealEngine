// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildTool;
using System.Collections.Generic;
using UnrealBuildBase;

[SupportedPlatforms("Win64")]
public class AutoRTFMTestsWithHotpatchTarget : AutoRTFMTestsTarget
{
	public AutoRTFMTestsWithHotpatchTarget(TargetInfo Target) : base(Target)
	{
		// Live Coding compiles every function with /hotpatch, which moves the magic
		// prefix of each open function behind 8 bytes of hot-patch padding, as in
		// the editor.
		bWithLiveCoding = true;
	}
}
