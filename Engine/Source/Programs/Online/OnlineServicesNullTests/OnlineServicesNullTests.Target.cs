// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using UnrealBuildTool;
using EpicGames.Core;
using UnrealBuildBase;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class OnlineServicesNullTestsTarget : TestTargetRules
{
	[CommandLine("-NoPreBuildTargets", Value = "false")]
	protected bool bUsePreBuildTargets = true;
	protected virtual string OnlineServicesNullTestsProjectName { get { return "OnlineServicesNullTests"; } }
	public OnlineServicesNullTestsTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;

		bCompileAgainstEngine = true; // Although the LLT framework finds the Engine module in the dependency graph, it currently is optimized to never compile against the engine for explicit tests like this one
		bCompileAgainstCoreUObject = true;
		bCompileAgainstApplicationCore = true;

		if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			bIsBuildingConsoleApplication = false;
		}

		bForceEnableExceptions = true; // Catch testing framework uses exceptions to abort from individual tests

		bMockEngineDefaults = true;
		bUsePlatformFileStub = true;

		// ICU data files don't need to be copied and deployed on Windows, enable it and do Unicode string tests shouldn't add much overhead
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			bCompileICU = false;
		}
	}
}