// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO; // for Path.Combine()

public class VerseTestScriptCmd : ModuleRules
{
	public VerseTestScriptCmd(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/Tests/VerseTestScriptCmd", VerseScope.InternalAPI);

		PublicIncludePathModuleNames.Add("Launch");

		PrivateDependencyModuleNames.AddRange(new string[]{
			"VerseProgramHostServices",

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
			"VerseCompiler",
			"VerseVMSocketDebugger",
			"VerseAssist",
			"VerseNative",
			"VerseRestricted",
		});

		if (Target.bUseVerseBPVM)
		{
			PrivateDependencyModuleNames.AddRange(new string[]{
				"ScriptDisassembler"
			});
		}

		foreach (string DefString in Target.GlobalDefinitions)
		{
			if (DefString.Contains("VK_FRAMEWORK=1"))
			{
				PrivateDependencyModuleNames.AddRange(new string[]{
					"EpicGamesTemporary",
					"VerseColors",
					"VerseExperimental",
					"VersePrint",
					"VerseSimulationMetadata",
					"VersePersonaMetadata",
					"EpicGamesEngineRestricted",
					"VerseJSON",
					"VerseSimulation",
					"VerseSpatialMath",
					"VerseTimer",
					"VerseModifier"
				});
				break;
			}
		}

		if (!Target.bUseVerseBPVM)
		{
			PrivateDependencyModuleNames.Add("TraceAnalysis");
		}

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
