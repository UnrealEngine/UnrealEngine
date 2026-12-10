// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms("Win64")]
public class ASDToolTarget : TargetRules
{
	public ASDToolTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		LaunchModuleName = "ASDTool";
		EnablePlugins.Add("UbaController");

		bBuildDeveloperTools = false;
		// Programs default bEnableTrace off. Without this, UE_TRACE_ENABLED=0 and
		// -trace / -tracehost / Insights auto-connect are compiled out.
		bEnableTrace = true;
		// Drop the inbound trace control listener: every worker process would otherwise bind a
		// TCP port and log "Control listening on port". -trace / -tracefile / -tracehost are unaffected.
		GlobalDefinitions.Add("UE_TRACE_ALLOW_TCP_CONTROL=0");

		bool bDebugOrDevelopment = Target.Configuration == UnrealTargetConfiguration.Debug || Target.Configuration == UnrealTargetConfiguration.DebugGame || Target.Configuration == UnrealTargetConfiguration.Development;
		bBuildWithEditorOnlyData = Target.Platform.IsInGroup(UnrealPlatformGroup.Desktop) && bDebugOrDevelopment;

		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = false;
		// BuildPatchServices otherwise creates a UObject during module startup. ASDTool uses only binary
		// BPS manifests, so disable the legacy UObject manifest path.
		GlobalDefinitions.Add("BUILDPATCHSERVICES_NOUOBJECT=1");
		bCompileAgainstApplicationCore = true;
		bCompileICU = false;

		bIsBuildingConsoleApplication = true;

		bForceCompileDevelopmentAutomationTests = false;
		bCompileWithStatsWithoutEngine = false;

		bUseLoggingInShipping = true;
		bLegalToDistributeBinary = true;

		WindowsPlatform.bUseBundledDbgHelp = false;
		WindowsPlatform.bPixProfilingEnabled = false;
		WindowsPlatform.bMergeIdenticalCOMDATs = true;
		WindowsPlatform.bStripUnreferencedSymbols = true;

		// Keep SQLite's native Win32 VFS; FMemory allocation is configured at runtime.
		bCompileCustomSQLitePlatform = false;
		GlobalDefinitions.Add("SQLITE_OS_OTHER=0");
		GlobalDefinitions.Add("SQLITE_OS_WIN=1");

		GlobalDefinitions.Add("AUTOSDKS_ENABLED=0");
		
		GlobalDefinitions.Add("ALLOW_LOG_FILE=0");
		GlobalDefinitions.Add("NOINITCRASHREPORTER=1");
	}
}
