// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.Collections.Generic;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class ZenLaunchTarget : TargetRules
{
	public ZenLaunchTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		LinkType = TargetLinkType.Monolithic;
		LaunchModuleName = "ZenLaunch";

		// Lean and mean
		bBuildDeveloperTools = false;

		// This app has no automation tests of its own, but leaving them enabled compiles Core's and Json's into it,
		// which costs roughly a third of this target's build time. To build with automation tests, set this to false
		// and set bForceCompileDevelopmentAutomationTests below (bForceDisableAutomationTests wins over it in UBT).
		bForceDisableAutomationTests = true;

		// Already the default for Program targets, kept explicit so the value is visible here. Note that accepting a
		// project argument and loading project-specific configuration does not depend on this; that comes from
		// UE::ProjectUtilities::ParseProjectDirFromCommandline, SetOverrideProjectDir and IS_PROGRAM.
		bBuildWithEditorOnlyData = true;

		// Currently this app is not linking against the engine, so we'll compile out references from Core to the rest of the engine
		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = false;
		bCompileAgainstApplicationCore = false;
		bCompileICU = false;

		// This app only launches a local zenserver, so it never reaches Zen's build-service telemetry. Opting out
		// keeps StudioTelemetry and the analytics modules behind it out of the build.
		GlobalDefinitions.Add("UE_ZEN_WITH_STUDIO_TELEMETRY=0");

		// to build with automation tests:
		// bForceCompileDevelopmentAutomationTests = true;

		// to enable tracing:
		// bEnableTrace = true;

		// This app is a console application, not a Windows app (sets entry point to main(), instead of WinMain())
		bIsBuildingConsoleApplication = true;

		// Reduce the final exe/pdb size
		WindowsPlatform.bStripUnreferencedSymbols = true;
		WindowsPlatform.bMergeIdenticalCOMDATs = true;
		WindowsPlatform.bUseBundledDbgHelp = false;
		WindowsPlatform.bPixProfilingEnabled = false;
	}
}
