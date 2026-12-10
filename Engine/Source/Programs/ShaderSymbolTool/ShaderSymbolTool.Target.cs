// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class ShaderSymbolToolTarget : TargetRules
{
	public ShaderSymbolToolTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		LaunchModuleName = "ShaderSymbolTool";
		SolutionDirectory = "Programs";

		bIsBuildingConsoleApplication = true;

		// The DDC graph is read from *Engine.ini, so the config system is required.
		bEnableConfigSystem = true;

		// Keep logging available.
		bLoggingToMemoryEnabled = true;
		bUseLoggingInShipping = true;

		// Required by DesktopPlatform, which cloud DDC uses for OIDC authentication.
		bCompileAgainstApplicationCore = true;

		// Trim everything we don't need to keep compile and startup cost low.
		bBuildDeveloperTools = false;
		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = false;
		bCompileCEF3 = false;
		bCompileFreeType = false;
		bCompileICU = false;
		bCompileWithAccessibilitySupport = false;
		bCompileWithPluginSupport = false;
		bForceDisableAutomationTests = true;
		bUsesSlate = false;
		bUseXGEController = false;
		bWithLiveCoding = false;
		bWithServerCode = false;

		WindowsPlatform.bUseBundledDbgHelp = false;
		WindowsPlatform.bPixProfilingEnabled = false;
		WindowsPlatform.bMergeIdenticalCOMDATs = true;
		WindowsPlatform.bStripUnreferencedSymbols = true;

		// Disable crash reporter and external profiling to remove threads and improve startup time.
		GlobalDefinitions.Add("NOINITCRASHREPORTER=1");
		GlobalDefinitions.Add("UE_EXTERNAL_PROFILING_ENABLED=0");
	}
}
