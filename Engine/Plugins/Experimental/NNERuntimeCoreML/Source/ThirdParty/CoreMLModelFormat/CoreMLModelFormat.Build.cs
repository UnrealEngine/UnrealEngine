// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class CoreMLModelFormat : ModuleRules
{
	public CoreMLModelFormat(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		if (!Target.bBuildEditor)
		{
			return;
		}

		PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "include"));

		string BinaryBasePath = Path.Combine(PluginDirectory, "Binaries", "ThirdParty", "CoreMLModelFormat");
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			string Arch = Target.Architectures.Contains(UnrealArch.X64) ? "x64" : "arm64";
			string BinaryPath = Path.Combine(BinaryBasePath, "Win64", Arch, "MLModelParser.dll");
			string OutputDirectory = (Target.Architecture == UnrealArch.Arm64) ? "$(TargetOutputDir)/arm64" : "$(TargetOutputDir)";

			RuntimeDependencies.Add(OutputDirectory + "/MLModelParser.dll", BinaryPath);
			PublicAdditionalLibraries.Add(Path.Combine(ModuleDirectory, "lib", "Win64", Arch, "MLModelParser.lib"));
		}
		else if(Target.Platform == UnrealTargetPlatform.Mac)
		{
			string BinaryPath = Path.Combine(BinaryBasePath, "Mac", "libMLModelParser.dylib");
			RuntimeDependencies.Add("$(TargetOutputDir)/libMLModelParser.dylib", BinaryPath);
			PublicAdditionalLibraries.Add(BinaryPath);
		}
		else if(Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
		{
			string BinaryFolder = Path.Combine(BinaryBasePath, "Unix", Target.Architecture.LinuxName);
			string BinaryPath = Path.Combine(BinaryFolder, "libMLModelParser.so");
			RuntimeDependencies.Add("$(TargetOutputDir)/libMLModelParser.so", BinaryPath);
			PublicAdditionalLibraries.Add(BinaryPath);
			PublicRuntimeLibraryPaths.Add(BinaryFolder);
		}
	}
}
