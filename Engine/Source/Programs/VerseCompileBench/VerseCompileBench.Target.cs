// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseCompileBenchTarget : TargetRules
{
	public VerseCompileBenchTarget(TargetInfo Target) : base(Target)
	{
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		bWarningsAsErrors = true;

		bLegalToDistributeBinary = true;

		SolutionDirectory = "Verse";
		LaunchModuleName = "VerseCompileBench";

		bBuildDeveloperTools = false;
		bBuildWithEditorOnlyData = true;

		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = true;
		bCompileChaosVisualDebuggerSupport = false;

		bHasExports = false;
		bIsBuildingConsoleApplication = true;
		bCompileICU = false;
		bFNameOutlineNumber = true;

		// Program targets compile trace out by default; this enables UE_TRACE_ENABLED so -trace=cpu produces a .utrace.
		bEnableTrace = true;

		GlobalDefinitions.Add("UE_USE_VIRTUAL_STACK_ALLOCATOR_FOR_SCRIPT_VM=1");
		GlobalDefinitions.Add("ALLOW_LOG_FILE=0");
		GlobalDefinitions.Add("PROPERTY_INIT_STATE_TRACKING_ENABLE_DEFAULT=0");
		GlobalDefinitions.Add("UNIX_PLATFORM_FILE_SPEEDUP_FILE_OPERATIONS=1");
		GlobalDefinitions.Add("NOINITCRASHREPORTER=1");

		// Lets Solaris' asset-usage injection recognize this program's mock MakeAsset (as it does VerseTestScriptCmd's),
		// so the synthetic project's generated asset references are collected and the asset-usage phase does real work.
		GlobalDefinitions.Add("WITH_VERSE_TEST=1");

		bUseLoggingInShipping = true;

		// Matches VerseTestScriptCmd so timings are comparable with its fixtures.
		bUseAutoRTFMCompiler = true;
		AutoRTFM.EnableModuleDefaults = true;

		// The shared benchmark driver lives in the VerseCompileBenchCore plugin (UncookedOnly, not enabled by default).
		EnablePlugins.Add("VerseCompileBenchCore");

		// VerseCompileBenchCore depends on Solaris and Verse modules; enabling those plugins would pull editor modules into this program.
		InternalPluginDependencies.Add("Solaris");
		InternalPluginDependencies.Add("Verse");
	}
}
