// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO; // for Path.Combine()

public class VerseTestScriptCmd : ModuleRules
{
	public VerseTestScriptCmd(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("MainLoop");
		if (Target.Platform == UnrealTargetPlatform.Android)
		{
			// Core's UPL must run before the low level tests' UPL, which wipes the Java sources Core's adds.
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(Utils.MakePathRelativeTo(GetModuleDirectory("Core"), Target.RelativeEnginePath), "Core_APL.xml"));
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(Utils.MakePathRelativeTo(GetModuleDirectory("LowLevelTestsRunner"), Target.RelativeEnginePath), "LowLevelTestsAndroid_UPL.xml"));
		}
		else if (Target.Platform == UnrealTargetPlatform.IOS)
		{
			// The launch code includes UIKit; Core and ApplicationCore use Metal and Core Animation, which the Launch module links otherwise.
			bRequiresPlatformSDK = true;
			PublicFrameworks.AddRange(new string[] { "Metal", "QuartzCore" });
		}

		SetupVerse("/Verse.org/Tests/VerseTestScriptCmd", VerseScope.InternalAPI);

		PublicIncludePathModuleNames.Add("Launch");

		PrivateDependencyModuleNames.AddRange(new string[]{
			"ApplicationCore",
			"Core",
			"CoreUObject",
			"Projects",
			"Solaris",
			"SolarisBridge",
			"SolarisTestUtils",
			"uLangCore",
			"uLangUE",
			"Verse",
			"VerseAssist",
			"VerseCompiler",
			"VerseNative",
			"VerseRestricted",
			"VerseVMSocketDebugger",
		});

		// The framework (vk) modules are always linked, but their Verse packages are only part of the
		// test environment when the harness is run with --framework. The harness needs this exact list
		// to strip those packages from the source project, so it is passed down as a definition.
		string[] FrameworkModules = new string[]{
			"EpicGamesEngineRestricted",
			"EpicGamesTemporary",
			"VerseColors",
			"VerseExperimental",
			"VerseJSON",
			"VerseModifier",
			"VersePersonaMetadata",
			"VersePrint",
			"VerseSimulation",
			"VerseSimulationMetadata",
			"VerseSpatialMath",
			"VerseTimer",
		};
		PrivateDependencyModuleNames.AddRange(FrameworkModules);
		PrivateDefinitions.Add("VERSE_TEST_FRAMEWORK_MODULES=\"" + string.Join("\",\"", FrameworkModules) + "\"");

		if (Target.bUseVerseBPVM)
		{
			PrivateDependencyModuleNames.AddRange(new string[]{
				"ScriptDisassembler"
			});
		}

		if (!Target.bUseVerseBPVM)
		{
			PrivateDependencyModuleNames.Add("TraceAnalysis");
		}

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
