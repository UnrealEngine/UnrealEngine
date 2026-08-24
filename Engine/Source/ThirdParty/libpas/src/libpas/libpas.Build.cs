// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using UnrealBuildTool;

public class libpas : ModuleRules
{
	public libpas(ReadOnlyTargetRules Target) : base(Target)
	{
		bRequiresPlatformSDK = true;
		
		// Disable static analysis for now.
		bDisableStaticAnalysis = true;

		CppCompileWarningSettings.UnreachableCodeWarningLevel = WarningLevel.Off;
		IWYUSupport = IWYUSupport.None;
		UnityFileTypes |= UnityFileType.C;
		CStandard = CStandardVersion.None;

		// Relative to the Engine/Source directory.
		string libpasDirectory = "ThirdParty/libpas";

		if (Target.Platform == UnrealTargetPlatform.Win64 && !Target.WindowsPlatform.Compiler.IsClang())
		{
			// Instead of compiling libpas on Windows, just use binaries that were prebuilt with clang-cl.
			Type = ModuleType.External;

            string libpasConfigName;
            switch (Target.Configuration)
            {
                case UnrealTargetConfiguration.Debug:
                    libpasConfigName = "DebugUE";
                    break;
                default:
                    libpasConfigName = "ReleaseUE";
                    break;
            }

			string ArchName = Target.Architecture == UnrealArch.Arm64 ? "ARM64" : "x64";
			PublicAdditionalLibraries.Add(Path.Combine(libpasDirectory, ArchName, libpasConfigName, "libpas.lib"));

			// libpas will always be statically linked on Windows.
			PublicDefinitions.Add("PAS_API=");
		}
		else if (Target.bUseAutoRTFMCompiler)
		{
			// PAS_API applies to variables too - which our AutoRTFM attributes don't work on. Instead of modifying every variable
			// in PAS to use a new `PAS_VAPI` or something like that we instead just pragma ignore the warnings for PAS.
			PublicDefinitions.Add("PAS_API=_Pragma(\"clang diagnostic push\") _Pragma(\"clang diagnostic ignored \\\"-Wignored-attributes\\\"\") LIBPAS_API _Pragma(\"clang diagnostic pop\")");
		}
		else
		{
			PublicDefinitions.Add("PAS_API=LIBPAS_API");
		}

		PublicDefinitions.Add("PAS_BAPI=PAS_API");

		// Let libpas know it's being built as part of UE.
		PublicDefinitions.Add("PAS_UE=1");

		// UE only sees the libpas includes in the ue_include subdirectory.
		PublicSystemIncludePaths.Add(Path.Combine(libpasDirectory, "src", "libpas", "ue_include"));

		bDisableAutoRTFMInstrumentation = true;
		bInjectAutoRTFMAttributeDisables = true;
	}
}
