// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildTool;
using System.Collections.Generic;
using UnrealBuildBase;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class AutoRTFMTestsWithPGOInstrumentationTarget : AutoRTFMTestsTarget
{
	public AutoRTFMTestsWithPGOInstrumentationTarget(TargetInfo Target) : base(Target)
	{
		bPGOProfile = true;
		AdditionalCompilerArguments += " -Xclang -mllvm -Xclang -vp-counters-per-site=2";
	}
}
