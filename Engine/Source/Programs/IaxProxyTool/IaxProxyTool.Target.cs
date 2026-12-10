// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms("Win64")]
public class IaxProxyToolTarget : TargetRules
{
	public IaxProxyToolTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		LaunchModuleName = "IaxProxyTool";

		bBuildDeveloperTools = false;
		bBuildWithEditorOnlyData = false;
		bCompileAgainstApplicationCore = true;
		bCompileAgainstCoreUObject = true;
		bCompileAgainstEngine = false;
		bCompileICU = false;
		bCompileNavmeshClusterLinks = false;
		bCompileNavmeshSegmentLinks = false;
		bCompileRecast = false;
		bCompileWithAccessibilitySupport = false;
		bForceDisableAutomationTests = true;
		bIsBuildingConsoleApplication = false;
		bUseLoggingInShipping = true;
		bUsesSlate = true;
		bWithLiveCoding = false;
		bWithServerCode = false;

		WindowsPlatform.bPixProfilingEnabled = false;

		GlobalDefinitions.Add("WITH_AUTOMATION_TESTS=0");
		GlobalDefinitions.Add("WITH_AUTOMATION_WORKER=0");
	}
}
