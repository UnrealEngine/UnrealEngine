// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO; // for Path.Combine()

public class VerseTestScriptCmd : ModuleRules
{
	public VerseTestScriptCmd(ReadOnlyTargetRules Target) : base(Target)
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

		// The harness uses CoreUObject's Internal APIs (VerseVM/VVMExecutionBlock.h).
		// Program modules are outside the engine scope, so UBT does not pass them CoreUObject's Internal include path.
		PrivateIncludePaths.Add(Path.Combine(GetModuleDirectory("CoreUObject"), "Internal"));

		PrivateDependencyModuleNames.AddRange(new string[]{
			"MainLoop",
			"ApplicationCore",
			"Core",
			"CoreUObject",
			"Projects",
			"VerseTestScriptCore",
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

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
