// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.Collections.Generic;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class UnrealConsoleTarget : TargetRules
{
	public UnrealConsoleTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
//		LinkType = TargetLinkType.Modular;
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

		bCompileAgainstApplicationCore = true; //!
		bUsesSlate = true; //!

		bBuildDeveloperTools = true; //!

		// Disabled whatever we can and we don't need
		bEnableTrace = false;
		bCompileCEF3 = false;
		bUsesCEF3 = false;
		bCompileICU = false;
		bCompileRecast = false;
		bUseGameplayDebugger = false;
		bCompileNavmeshClusterLinks = false;
		bCompileNavmeshSegmentLinks = false;
		bWithLiveCoding = false;
		bIncludePluginsForTargetPlatforms = false;
		bCompileChaosVisualDebuggerSupport = false;
		bCompileRewindDebuggerSupport = false;

		// Drops Core's WinPixEventRuntime dep so PIXExternalProfiler.cpp compiles out.
		// Without this, the standalone logs an Error every commandlet call because
		// WinPixEventRuntime.dll isn't shipped with the export. -nullrhi anyway.
		WindowsPlatform.bPixProfilingEnabled = false;

		OptedInModulePlatforms = new UnrealTargetPlatform[] { Target.Platform };

		GlobalDefinitions.Add("AUTOSDKS_ENABLED=0");
		GlobalDefinitions.Add("UE_WITH_TURNKEY_SUPPORT=0");
		GlobalDefinitions.Add("CSV_PROFILER=0");
		GlobalDefinitions.Add("USE_LOCALIZED_PACKAGE_CACHE=0");
	}
}
