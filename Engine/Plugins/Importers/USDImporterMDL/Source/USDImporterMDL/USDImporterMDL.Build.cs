// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

public class USDImporterMDL : ModuleRules
{
	public USDImporterMDL(ReadOnlyTargetRules Target) : base(Target)
	{
		bUseRTTI = true;

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Engine",
				"MDLImporter", // Always add the dependency so we don't have to #ifdef our code that uses the MDLImporter includes directly
				"RHI", // Because the MDL shader translator uses GMaxRHIShaderPlatform
				"UnrealUSDWrapper", // Needed to link with USD and its dependencies, like Python
				"USDClasses", // To register the render context
				"USDSchemas", // Because the MDL schema translator actually derives the MDL schema translator
				"USDUtilities", // To register the new schema translator
			}
		);

		bool bUseUsdMemoryOverloadsIfSupported = false;
		bool bEnableUsdMemoryOverloads = (EnableUsdSdk(Target) && bUseUsdMemoryOverloadsIfSupported) &&
			((Target.Platform == UnrealTargetPlatform.Win64 && Target.Architecture == UnrealArch.X64) //||
			//Target.Platform == UnrealTargetPlatform.Mac ||
			//Target.Platform == UnrealTargetPlatform.Linux
			);
		if (!bEnableUsdMemoryOverloads)
		{
			PrivateDefinitions.Add("SUPPRESS_PER_MODULE_INLINE_FILE"); // This module does not use core's standard operator new/delete overloads
		}

		if (Target.bBuildEditor)
		{
			// Note: This path must match whatever the MDLImporter.Build.cs is actually using
			string ExpectedMDLSDKPath = Path.GetFullPath(Path.Combine(EngineDirectory, "Restricted/NotForLicensees/Source/ThirdParty/Enterprise/mdl-sdk-349500.8766a/include"));
			if (Directory.Exists(ExpectedMDLSDKPath))
			{
				// Conditionally adding this define lets us not register the schema translator if the SDK is not usable anyway
				PrivateDefinitions.Add("USE_MDLSDK");
			}
		}
	}
	bool EnableUsdSdk(ReadOnlyTargetRules Target)
	{
		bool bEnableUsdSdk = (
			Target.WindowsPlatform.Compiler != WindowsCompiler.Intel &&
			Target.StaticAnalyzer == StaticAnalyzer.None
		);

		// Don't enable USD when running the include tool because it has issues parsing Boost headers
		if (Target.GlobalDefinitions.Contains("UE_INCLUDE_TOOL=1"))
		{
			bEnableUsdSdk = false;
		}

		if (!Target.bCompilePython)
		{
			bEnableUsdSdk = false;
		}

		bool bIsGameOrMonolithic = Target.LinkType == TargetLinkType.Monolithic || Target.Type == TargetType.Client || Target.Type == TargetType.Server || Target.Type == TargetType.Game;
		if (bEnableUsdSdk &&
			bIsGameOrMonolithic &&
			((Target.StaticAllocator != StaticAllocatorType.Ansi) || !Target.GlobalDefinitions.Contains("UE_USE_MALLOC_FILL_BYTES=0"))
		)
		{
			bEnableUsdSdk = false;
		}

		return bEnableUsdSdk;
	}
}
