// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// Base for builder worker targets; and the shared build environment that every build worker is validated against.
// As a target, it has no build functions and is not meant to be packaged or run.
[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class DerivedDataBuildWorkerTarget : TargetRules
{
	public DerivedDataBuildWorkerTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		// A worker that changes a setting requiring a unique build environment fails to build.
		BuildEnvironment = TargetBuildEnvironment.Shared;
		SharedEnvironmentBaseTargetName = "DerivedDataBuildWorker";

		SolutionDirectory = "Programs/BuildWorker";
		LaunchModuleName = "DerivedDataBuildWorker";

		bLoggingToMemoryEnabled				= true;
		bUseLoggingInShipping				= true;

		bCompileCEF3						= false;
		bCompileFreeType					= false;
		bCompileICU 						= false;
		bCompileWithAccessibilitySupport	= false;
		bCompileWithPluginSupport			= false;
		bEnableConfigSystem					= false;
		bUsesSlate							= false;
		bUseXGEController					= false;
		bWithLiveCoding						= false;
		bWithServerCode						= false;

		bForceDisableAutomationTests		= true;

		bIsBuildingConsoleApplication		= true;
		bBuildWithEditorOnlyData			= true;
		bBuildDeveloperTools				= false;
		bCompileAgainstEngine				= false;
		bCompileAgainstCoreUObject			= false;
		bCompileAgainstApplicationCore		= true;
		bNeedsExtraShaderFormats			= true;
		// TODO: I want to use static CRT in the future, but it causes link issues today likely due to 3rd party libraries
		//bUseStaticCRT						= true;

		WindowsPlatform.bUseBundledDbgHelp = false;
		WindowsPlatform.bPixProfilingEnabled = false;
		WindowsPlatform.bStageAgilitySDKRuntime = false;
		WindowsPlatform.bMergeIdenticalCOMDATs = true;
		WindowsPlatform.bStripUnreferencedSymbols = true;

		// Disable logging to a file to improve worker performance.
		GlobalDefinitions.Add("ALLOW_LOG_FILE=0");
		// Linking against wer.lib/wer.dll causes XGE to bail when the worker is run on a Windows 8 machine.
		// TODO: Is this necessary with a Windows 10 minimum and past the end of support for Windows 10?
		GlobalDefinitions.Add("ALLOW_WINDOWS_ERROR_REPORT_LIB=0");
		// Disable initialization of the crash reporter, which removes another thread being created.
		GlobalDefinitions.Add("NOINITCRASHREPORTER=1");
		// Disable external profiling to improve startup time.
		GlobalDefinitions.Add("UE_EXTERNAL_PROFILING_ENABLED=0");

		// Global definitions must match between the workers which means this applies to every worker.
		if (bShaderCompilerWorkerTrace)
		{
			GlobalDefinitions.Add("LLM_ENABLED_IN_CONFIG=1");
			GlobalDefinitions.Add("UE_MEMORY_TAGS_TRACE_ENABLED=1");
			bEnableTrace = true;
		}
	}
}