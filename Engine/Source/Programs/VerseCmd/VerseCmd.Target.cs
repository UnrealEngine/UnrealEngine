// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseCmdTarget : TargetRules
{
	public VerseCmdTarget(TargetInfo Target) : base(Target)
	{
		Name = "verse";
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		bWarningsAsErrors = true;

		bLegalToDistributeBinary = true;

		SolutionDirectory = "Verse";
		LaunchModuleName = "VerseCmd";

		// Lean and mean
		bBuildDeveloperTools = false;
		bCompileICU = false;
		// Use editor-only data
		bBuildWithEditorOnlyData = true;

		// Currently this module is not linking against the engine, so we'll compile out references from Core to the rest of the engine
		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = true;

		// This module has no exports, so no need to verify that a .lib and .exp file was emitted by the linker.
		bHasExports = false;

		// This is a console application, not a Windows app (sets entry point to main(), instead of WinMain())
		bIsBuildingConsoleApplication = true;

		// Allow for disabling writing out the logfile, since in `PreSubmitTest.py` we run this target simultaneously
		// multiple times, and doing so would cause writing them out to stomp each other.
		GlobalDefinitions.Add("ALLOW_LOG_FILE=0");

		// Disable crash reporter to improve startup times.
		GlobalDefinitions.Add("NOINITCRASHREPORTER=1");

		bUseLoggingInShipping = true;
		bUseAutoRTFMCompiler = true;
		AutoRTFM.EnableModuleDefaults = true;
		bUseVerseBPVM = false;
	}
}
