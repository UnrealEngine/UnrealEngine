// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using UnrealBuildTool;
using UnrealBuildTool.Rules;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class UnrealConsoleTarget : TargetRules
{
	public static bool bBuildAsEditorTarget = true;

	public UnrealConsoleTarget(TargetInfo Target) : base(Target)
	{
		LinkType = TargetLinkType.Monolithic;

		if (bBuildAsEditorTarget)
		{
		    Type = TargetType.Editor;
		    bExplicitTargetForType = true;
		    bGenerateProgramProject = true;
		    bLegalToDistributeBinary = true;
			SolutionDirectory = "Programs/UnrealConsole";
		}
		else
		{
			Type = TargetType.Program;
		}

		LaunchModuleName = "UnrealConsole";
		BuildEnvironment = TargetBuildEnvironment.Unique;

		// When built against an external -project=, write the executable next to its receipt under the
		// project's Binaries (e.g. <Lyra>/Binaries/Win64/UnrealConsole.exe). UBT only auto-redirects the
		// exe to the project dir for Type==Program targets (UEBuildTarget.bIsUniqueBuildProgramWithExternalProject);
		// as an Editor target the exe otherwise defaults to Engine/Binaries even though the receipt goes to
		// the project. An absolute OutputFile overrides that. With no -project, OutputFile stays null and the
		// exe lands in Engine/Binaries as usual.
		if (bBuildAsEditorTarget && Target.ProjectFile != null)
		{
			string ExeName = UEBuildTargetExtensions.MakeExecutableFileName(
				LaunchModuleName, DecoratedSeparator, Target.Platform, Target.Configuration,
				Target.Architectures, UndecoratedConfiguration);
			OutputFile = System.IO.Path.Combine(
				Target.ProjectFile.Directory.FullName, "Binaries", Target.Platform.ToString(), ExeName);
		}

		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		bIsBuildingConsoleApplication = true;

		if (bBuildAsEditorTarget)
		{
		    // Editor targets build a -Cmd console companion by default. UnrealConsole is already a console
		    // app (bIsBuildingConsoleApplication), so the companion is redundant and its GUI-subsystem link
		    // fails looking for WinMain (we provide wmain via INT32_MAIN). Mirrors LiveLinkHub.Target.cs.
		    bBuildAdditionalConsoleApp = false;
		}	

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

		if (bBuildAsEditorTarget)
		{
		    // Project plugins that don't compile in this headless editor build and aren't needed for asset
		    // inspection. CheatExplorer needs the ImGui plugin (not enabled here).
		    DisablePlugins.Add("CheatExplorer");
    
		    // Per-module disables: Verse automation-test modules that live in plugins whose runtime modules are
		    // essential, so the whole plugin can't be DisablePlugins'd. QuestFramework and ProgressionCore ship
		    // the real quest/progression runtime. QuestTests and ProgressionCoreTests implement Verse TEST_Bridge_*
		    // native-interop functions whose Verse-side glue is only generated when the Verse compiler processes
		    // their .native.verse files — which doesn't happen in this build — so they link-fail with unresolved
		    // externals. (EntityFrameworkTests/ComponentTestSuite used to be disabled here too; it now builds
		    // after guarding its automation tests on WITH_AUTOMATION_TESTS in LandscapeMeshComponentTest.cpp.)
		    DisablePluginModules.Add("QuestFramework", new HashSet<string> { "QuestTests" });
		    DisablePluginModules.Add("ProgressionCore", new HashSet<string> { "ProgressionCoreTests" });

			// TEMPORARY UNTIL THE MCP REFACTOR IS DONE!
		    DisablePluginModules.Add("ModelContextProtocol", new HashSet<string> { "ModelContextProtocolEditor", "ModelContextProtocolEditorTests" });
		}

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
		// targets that remove Android TP need to disable this or it will cause UBT errors (note, this would be better managed
		// in AndroidDeviceProfileSelector.Builkd.cs to detect if the AndroidTP is being built, but that may not be possible)
		GlobalDefinitions.Add("WITH_ANDROID_DEVICE_DETECTION=0");

		// Apple module won't work on Windows when using OptedInModulePlatforms
		// NOTE: Is there a way to specify in the plugin that it needs the Mac target platform?
		if (Platform != UnrealTargetPlatform.Mac)
		{
			DisablePlugins.Add("AppleProResDecoderElectra");
			DisablePlugins.Add("AppleProResMedia");
		}


		GlobalDefinitions.Add("AUTOSDKS_ENABLED=0");
		GlobalDefinitions.Add("UE_WITH_TURNKEY_SUPPORT=0");
		GlobalDefinitions.Add("CSV_PROFILER=0");
		GlobalDefinitions.Add("USE_LOCALIZED_PACKAGE_CACHE=0");

		// As an Editor-type target, AndroidDeviceProfileSelector's editor block is taken and pulls
		// in the Android-only AndroidDeviceDetection module, which OptedInModulePlatforms={Win64}
		// rejects. Its Build.cs honors this define to skip that module + dep.

		// P2P is likely disabled in a project when Monolithic, so disable here to match - likely will not be
		// needed anyway in UnrealConsole
		GlobalDefinitions.Add("WITH_EOS_P2P=0");

	}
}
