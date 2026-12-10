// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO; // for Path.Combine()

public class VerseCLR : ModuleRules
{
	public VerseCLR(ReadOnlyTargetRules Target) : base(Target)
	{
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
		SetupVerse("/Verse.org/VerseCLR", VerseScope.PublicAPI);

		PrivateDependencyModuleNames.AddRange(new string[]{
			"MainLoop",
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
