// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// Cooks the packages of a project without Engine or an editor. The cooker knows no asset type: a project derives its
// cooker target from this one and adds the modules of its asset types and their cookers to ExtraModuleNames.
[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class UnrealCookerTarget : TargetRules
{
	public UnrealCookerTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		LaunchModuleName = "CookerLaunch";
		SolutionDirectory = "Programs";

		// For the modules of the project that derives from this target.
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		bIsBuildingConsoleApplication = true;
		bEnableConfigSystem = true;
		bLoggingToMemoryEnabled = true;
		bUseLoggingInShipping = true;

		// Cooking is editor code. It needs neither Engine nor Slate.
		bCompileAgainstEditor = true;
		bBuildWithEditorOnlyData = true;
		bCompileAgainstCoreUObject = true;
		bCompileAgainstApplicationCore = true;
		bCompileAgainstEngine = false;
		bBuildDeveloperTools = false;
		// The RHI needs the shader platform names of every platform this cooks for
		bNeedsExtraShaderFormats = true;
		bUsesSlate = false;
		bCompileCEF3 = false;
		bCompileFreeType = false;
		bCompileWithAccessibilitySupport = false;
		bCompileWithPluginSupport = false;
		bForceDisableAutomationTests = true;
		bWithLiveCoding = false;
		bWithServerCode = false;

		// Required by IConsoleManager.h when using bCompileAgainstEditor.
		GlobalDefinitions.Add("ALLOW_OTHER_PLATFORM_CONFIG=1");
		GlobalDefinitions.Add("NOINITCRASHREPORTER=1");
	}
}
