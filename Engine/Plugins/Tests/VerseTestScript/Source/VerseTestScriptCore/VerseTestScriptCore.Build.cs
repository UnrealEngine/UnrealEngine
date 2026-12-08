// Copyright Epic Games, Inc. All Rights Reserved.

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
