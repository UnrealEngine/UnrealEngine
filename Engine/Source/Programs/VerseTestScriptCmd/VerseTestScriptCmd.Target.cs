// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildTool;

public class VerseTestScriptCmdTarget : TargetRules
{
	[CommandLine("-NoVirtualStackAllocator")]
	public bool bForceNoVirtualStackAllocator = false;

	// TODO: Might be useful to promote this to a general Target.cs setting at some point in the future.
	[CommandLine("-AllowLogFile")]
	public bool bAllowLogFile = false;

	public VerseTestScriptCmdTarget(TargetInfo Target) : base(Target)
	{
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		bWarningsAsErrors = true;

		bLegalToDistributeBinary = true;

		SolutionDirectory = "Verse";
		LaunchModuleName = "VerseTestScriptCmd";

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

		// No Localization
		bCompileICU = false;

		// Fortnite has this enabled so let's enable it here as well
		bFNameOutlineNumber = true;

		if (!bForceNoVirtualStackAllocator)
		{
			GlobalDefinitions.Add("UE_USE_VIRTUAL_STACK_ALLOCATOR_FOR_SCRIPT_VM=1");
		}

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
		
		GlobalDefinitions.Add("PROPERTY_INIT_STATE_TRACKING_ENABLE_DEFAULT=0");

		GlobalDefinitions.Add("UNIX_PLATFORM_FILE_SPEEDUP_FILE_OPERATIONS=1");

		// Disable crashreporter to improve startup time.
		GlobalDefinitions.Add("NOINITCRASHREPORTER=1");

		// Allow for handling test mocking in runtime codepaths
		GlobalDefinitions.Add("WITH_VERSE_TEST=1");

		// /Verse.org/Simulation has no world here; CoroUtils supplies its clock and Sleep instead.
		GlobalDefinitions.Add("UE_VERSE_SIMULATION_OVERRIDES=1");

		bUseLoggingInShipping = true;

		bUseAutoRTFMCompiler = true;
		AutoRTFM.EnableModuleDefaults = true;
	}
}
