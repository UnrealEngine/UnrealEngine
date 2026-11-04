// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildTool;

public class VerseCLRTarget : TargetRules
{
	[CommandLine("-AllowLogFile")]
	public bool bAllowLogFile = false;

	public VerseCLRTarget(TargetInfo Target) : base(Target)
	{
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		bWarningsAsErrors = true;

		bLegalToDistributeBinary = true;

		SolutionDirectory = "Verse";
		LaunchModuleName = "VerseCLR";
		ExtraModuleNames.Add("VerseBenchmarkNative");

		// Lean and mean
		bBuildDeveloperTools = false;
		// Use editor-only data
		bBuildWithEditorOnlyData = true;

		// Currently this module is not linking against the engine, so we'll compile out references from Core to the rest of the engine
		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = true;
		bCompileChaosVisualDebuggerSupport = false;

		// This module has no exports, so no need to verify that a .lib and .exp file was emitted by the linker.
		bHasExports = false;

		// This is a console application, not a Windows app (sets entry point to main(), instead of WinMain())
		bIsBuildingConsoleApplication = true;

		// Allow for disabling writing out the logfile, since in `PreSubmitTest.py` we run this target simultaneously
		// multiple times, and doing so would cause writing them out to stomp each other.
		if (!bAllowLogFile)
		{
			GlobalDefinitions.Add("ALLOW_LOG_FILE=0");
		}
		else
		{
			GlobalDefinitions.Add("ALLOW_LOG_FILE=1");
		}

		bUseLoggingInShipping = true;

		bUseAutoRTFMCompiler = true;
		AutoRTFM.EnableModuleDefaults = true;

		bWithGCBarrier = true;
	}
}
