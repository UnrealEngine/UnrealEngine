// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseTestScriptCore : ModuleRules
{
	public VerseTestScriptCore(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/Tests/VerseTestScriptCmd", VerseScope.InternalAPI);

		bAllowModuleMerging = false;

		PublicDependencyModuleNames.AddRange(new string[]{
			"Core",
			"CoreUObject",
		});

		PrivateDependencyModuleNames.AddRange(new string[]{
			"ApplicationCore",
			"AutoRTFM",
			"EpicGamesEngineRestricted",
			"EpicGamesTemporary",
			"IrisCore",
			"Json",
			"NetCore",
			"Projects",
			"Solaris",
			"SolarisBridge",
			"SolarisTestUtils",
			"uLangCore",
			"uLangDigests",
			"uLangUE",
			"Verse",
			"VerseAssist",
			"VerseColors",
			"VerseCompiler",
			"VerseExperimental",
			"VerseJSON",
			"VerseModifier",
			"VerseNative",
			"VersePersonaMetadata",
			"VersePredicts",
			"VersePrint",
			"VerseRestricted",
			"VerseSimulation",
			"VerseSimulationMetadata",
			"VerseSpatialMath",
			"VerseVMCodeGen",
			"VerseVMSocketDebugger",
		});

		if (Target.bUseVerseBPVM)
		{
			PrivateDependencyModuleNames.Add("ScriptDisassembler");
		}
		else
		{
			PrivateDependencyModuleNames.Add("TraceAnalysis");
		}

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
