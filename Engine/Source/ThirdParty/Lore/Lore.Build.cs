// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using UnrealBuildTool;

public class Lore : ModuleRules
{
	public Lore(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		string DllName = string.Empty;
		string DllStagedName = string.Empty;
		string LibName = string.Empty;
		string PdbName = string.Empty;
		string PlatformDir = string.Empty;
		if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			DllName = "lore.dylib";
			DllStagedName = "liblore.dylib";
			PlatformDir = "Mac";
		}
		else if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			DllName = "liblore.so";
			DllStagedName = DllName;
			PlatformDir = "Linux";
		}
		else
		{
			DllName = "lore.dll";
			DllStagedName = DllName;
			LibName = "lore.dll.lib";
			PdbName = "lore.dll.pdb";
			PlatformDir = "Win64";
		}

		string LoreIncDir = Path.Combine(ModuleDirectory, "SDK", "Include");
		string LoreDllDir = Path.Combine(ModuleDirectory, "SDK", "Bin", PlatformDir);

		bool bSupportedPlatform = Target.Platform == UnrealTargetPlatform.Win64 || Target.Platform == UnrealTargetPlatform.Linux || Target.Platform == UnrealTargetPlatform.Mac;
		bool bSupportedArchitecture = Target.Platform == UnrealTargetPlatform.Mac // Lore binaries are arm64-only on Mac and x64-only elsewhere.
			? !Target.Architectures.Contains(UnrealArch.X64)
			: !Target.Architectures.Contains(UnrealArch.Arm64);
		if (bSupportedPlatform && bSupportedArchitecture)
		{
			string LoreLibDir = Path.Combine(ModuleDirectory, "SDK", "Lib", PlatformDir);
			string LorePdbDir = Path.Combine(ModuleDirectory, "SDK", "Bin", PlatformDir);

			// Set this env var to override the location of the Lore header, lib, dll and pdb.
			// You may need to restart Visual Studio when you change the env var.
			string SdkPath = Environment.GetEnvironmentVariable("LORE_SDK_PATH");
			if (SdkPath != null)
			{
				LoreIncDir = SdkPath;
				LoreLibDir = SdkPath;
				LoreDllDir = SdkPath;
				LorePdbDir = SdkPath;
			}

			string LibPath = Path.Combine(LoreLibDir, LibName);
			string DllPath = Path.Combine(LoreDllDir, DllName);
			string PdbPath = Path.Combine(LorePdbDir, PdbName);
			
			// Tools that only link Lore transitively (e.g. ShaderCompileWorker and UnrealPak via Core -> Virtualization) never load it.
			// Staging it from them makes several build graph nodes output the same lore.dll with different timestamps.
			bool bStageLore = Target.Type != TargetType.Program || Target.bBuildEditor || Target.Name == "SubmitTool" || Target.Name == "UnrealVirtualizationTool";
			if (bStageLore)
			{
				RuntimeDependencies.Add(Path.Combine("$(TargetOutputDir)", DllStagedName), DllPath, StagedFileType.NonUFS);

				if (Target.Platform == UnrealTargetPlatform.Win64)
				{
					RuntimeDependencies.Add(Path.Combine("$(TargetOutputDir)", PdbName), PdbPath, StagedFileType.DebugNonUFS);
				}
			}

			PrivateIncludePaths.Add(LoreIncDir);
			if (Target.Platform == UnrealTargetPlatform.Win64)
			{
				PublicAdditionalLibraries.Add(LibPath);
			}
			else
			{
				PublicAdditionalLibraries.Add(DllPath);
			}

			PublicDefinitions.Add($"LORE_LIBRARY_NAME=\"{DllStagedName}\"");
			PublicDefinitions.Add("WITH_URC2=1");
		}
		else
		{
			PublicDefinitions.Add("WITH_URC2=0");
		}
		
		// Allow the header to be included even if Lore is not used.
		PublicSystemIncludePaths.Add(LoreIncDir);
	}
}
