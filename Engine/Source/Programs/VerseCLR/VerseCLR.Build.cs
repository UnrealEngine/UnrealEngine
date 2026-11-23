// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO; // for Path.Combine()

public class VerseCLR : ModuleRules
{
	public VerseCLR(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("MainLoop");
		SetupVerse("/Verse.org/VerseCLR", VerseScope.PublicAPI);

		PublicIncludePathModuleNames.Add("Launch");

		PrivateDependencyModuleNames.AddRange(new string[]{
			"ApplicationCore",
			"Core",
			"CoreUObject",
			"Projects",
			"SolarisBridge",
			"ScriptDisassembler",
			"Solaris",
			"SolarisTestUtils",
			"uLangUE",
			"uLangCore",
			"VerseCompiler",
			"VerseVMCodeGen",
			"VerseNative",
			"Verse",
			"VerseJSON",
			"VerseSpatialMath",
		});

		if (Target.bUseVerseBPVM)
		{
			PrivateDependencyModuleNames.AddRange(new string[]{
				"VerseColors",
				"VerseRestricted",
				"VersePrint",
			});

			//VK_FRAMEWORK modules
			PrivateDependencyModuleNames.AddRange(new string[]{
				"VerseExperimental",
				"VerseSimulationMetadata",
				"EpicGamesTemporary"
			});
		}

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
