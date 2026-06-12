// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.Collections.Generic;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class UnrealConsoleTarget : TargetRules
{
	public UnrealConsoleTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		LaunchModuleName = "UnrealConsole";
		BuildEnvironment = TargetBuildEnvironment.Unique;

		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		bIsBuildingConsoleApplication = true;

		DebugInfo = DebugInfoMode.Engine; //!
		EnableDebugInfoPlugins.Add("PerforceSourceControl");
		EnableDebugInfoPlugins.Add("PythonScriptPlugin");

		bCompileAgainstCoreUObject = true;
		bCompileAgainstEngine = true; //!
		bCompileAgainstEditor = true;
		bBuildWithEditorOnlyData = true;
		bCompilePython = true;
		bUseLoggingInShipping = true;
		bCompileWithPluginSupport = true;

		// WITH_DEV_AUTOMATION_TESTS=0 (and WITH_PERF_AUTOMATION_TESTS=0): keep automation-test code out of this
		// headless tool. It strips the test bodies (~13 MB) and is why AutomationTestToolset isn't shipped —
		// with no tests compiled in, its IAutomationControllerManager queries would find nothing to run.
		// NOTE: this does NOT hide the ToolsetRegistry test-fixture toolsets (FakeToolset, ManifestBakerTest):
		// their UCLASS *headers* are unguarded, so UHT still registers the classes regardless of this flag.
		// The scoped name filter in UnrealConsole.cpp's toolset scan is what actually excludes those.
		bForceDisableAutomationTests = true;

		// some non-default plugins needed for MCP 
		EnablePlugins.Add("ModelContextProtocol");
		EnablePlugins.Add("ToolsetRegistry");

		bCompileAgainstApplicationCore = true; //!
		bUsesSlate = true; //!

		bBuildDeveloperTools = true; //!

		// Disabled whatever we can and we don't need
		bEnableTrace = false;
		bCompileCEF3 = false;
		bUsesCEF3 = false;
		bCompileICU = false;
		bWithLiveCoding = false;
		bIncludePluginsForTargetPlatforms = false;
		bCompileChaosVisualDebuggerSupport = false;
		bCompileRewindDebuggerSupport = false;

		WindowsPlatform.bPixProfilingEnabled = false;
		WindowsPlatform.PdbPageSize = 16384;
		WindowsPlatform.bUseBundledDbgHelp = false;

		OptedInModulePlatforms = new UnrealTargetPlatform[] { Target.Platform };

		GlobalDefinitions.Add("AUTOSDKS_ENABLED=0");
		GlobalDefinitions.Add("UE_WITH_TURNKEY_SUPPORT=0");
		GlobalDefinitions.Add("CSV_PROFILER=0");
		GlobalDefinitions.Add("USE_LOCALIZED_PACKAGE_CACHE=0");

	}
}
