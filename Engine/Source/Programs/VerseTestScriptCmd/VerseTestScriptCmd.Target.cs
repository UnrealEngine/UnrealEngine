// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildBase;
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
		// Android: no JNI or Java-side engine code, as the low level tests (TestTargetRules).
		if (Target.Platform == UnrealTargetPlatform.Android)
		{
			bUseAndroidJni = false;
			GlobalDefinitions.Add("USE_ANDROID_INPUT=0");
			GlobalDefinitions.Add("USE_ANDROID_OPENGL=0");
			GlobalDefinitions.Add("USE_ANDROID_LAUNCH=0");

			// An APK started by the low level tests' TestActivity; export only the entry points it calls.
			bDeployAfterCompile = true;
			DirectoryReference IntermediateDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Intermediate", "Android");
			FileReference VersionScript = FileReference.Combine(IntermediateDir, $"VerseTestScriptCmd-{Name}.ldscript");
			DirectoryReference.CreateDirectory(IntermediateDir);
			FileReference.WriteAllTextIfDifferent(VersionScript,
				"{ global: _Znwm*; _Znam*; _ZdlPv*; _ZdaPv*; JNI_OnLoad; Java_com_epicgames_unreal_tests_TestActivity_runTests; local: *; };");
			AdditionalLinkerArguments += " -Wl,--version-script=\"" + VersionScript + "\"";
			// Without JNI there is no asset manager; the program supplies null-safe wrappers.
			AdditionalLinkerArguments += " -Wl,--wrap=AAssetManager_open -Wl,--wrap=AAssetManager_openDir";
		}
		// IOS: an app bundle, which is what a device installs, as the low level tests (TestTargetRules); main() is still the entry point.
		if (Target.Platform == UnrealTargetPlatform.IOS)
		{
			bIsBuildingConsoleApplication = false;
		}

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
		
		GlobalDefinitions.Add("UNIX_PLATFORM_FILE_SPEEDUP_FILE_OPERATIONS=1");

		// Disable crashreporter to improve startup time.
		GlobalDefinitions.Add("NOINITCRASHREPORTER=1");

		// Every run pays for these, and test runs are short and numerous: the external profiler integrations probe for
		// their DLLs from static initializers, and mimalloc frees every heap at exit, which only matters for a library
		// that is unloaded before its process ends.
		GlobalDefinitions.Add("UE_EXTERNAL_PROFILING_ENABLED=0");
		GlobalDefinitions.Add("MI_SKIP_COLLECT_ON_EXIT=1");

		// Allow for handling test mocking in runtime codepaths
		GlobalDefinitions.Add("WITH_VERSE_TEST=1");

		// /Verse.org/Simulation has no world here; CoroUtils supplies its clock and Sleep instead.
		GlobalDefinitions.Add("UE_VERSE_SIMULATION_OVERRIDES=1");

		bUseLoggingInShipping = true;

		bUseAutoRTFMCompiler = true;
		AutoRTFM.EnableModuleDefaults = true;
	}
}
