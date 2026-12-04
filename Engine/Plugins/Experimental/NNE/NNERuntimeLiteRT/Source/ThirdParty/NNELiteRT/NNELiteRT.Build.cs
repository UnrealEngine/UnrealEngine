// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class NNELiteRT : ModuleRules
{
	public NNELiteRT(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		PublicSystemIncludePaths.Add(Path.Combine(ModuleDirectory, "Internal"));

		string LiteRtPlatformRelativePath = Path.Combine("Binaries", "ThirdParty", "NNELiteRT");
		string SharedLibFileName = "UNSUPPORTED_PLATFORM";

		if (Target.Platform == UnrealTargetPlatform.Win64 && Target.Architectures.Contains(UnrealArch.X64))
		{
			LiteRtPlatformRelativePath = Path.Combine(LiteRtPlatformRelativePath, "Win64");
			string LiteRtPlatformPath = Path.Combine(PluginDirectory, LiteRtPlatformRelativePath);

			SharedLibFileName = "libLiteRt.dll";
			string SharedLibSrcPath = Path.Combine(LiteRtPlatformPath, SharedLibFileName);

			PublicDelayLoadDLLs.Add(SharedLibFileName);
			RuntimeDependencies.Add(SharedLibSrcPath);

			PublicAdditionalLibraries.Add(Path.Combine(ModuleDirectory, "lib", "Win64", "Release", "libLiteRt.lib"));
		}
		else if (Target.Platform == UnrealTargetPlatform.Android && Target.Architectures.Contains(UnrealArch.Arm64))
		{
			LiteRtPlatformRelativePath = Path.Combine(LiteRtPlatformRelativePath, "Android", "arm64-v8a");
			string LiteRtPlatformPath = Path.Combine(PluginDirectory, LiteRtPlatformRelativePath);

			SharedLibFileName = "libLiteRt.so";

			// NOTE: any change here must be mirrored in NNERuntimeLiteRT_UPL.xml.
			string SharedLibSrcPath = Path.Combine(LiteRtPlatformPath, SharedLibFileName);

			RuntimeDependencies.Add(SharedLibSrcPath);
			PublicAdditionalLibraries.Add(SharedLibSrcPath);

			string ModulePathRelative = Utils.MakePathRelativeTo(ModuleDirectory, Target.RelativeEnginePath);
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModulePathRelative, "NNERuntimeLiteRT_UPL.xml"));

			PublicDefinitions.Add("LITERT_SHAREDLIB_FILENAME_ONLY=1");
		}
		else if ((Target.Platform == UnrealTargetPlatform.Linux && Target.Architectures.Contains(UnrealArch.X64))
			|| (Target.Platform == UnrealTargetPlatform.LinuxArm64 && Target.Architectures.Contains(UnrealArch.Arm64)))
		{
			LiteRtPlatformRelativePath = Path.Combine(LiteRtPlatformRelativePath, Target.Platform.ToString());
			string LiteRtPlatformPath = Path.Combine(PluginDirectory, LiteRtPlatformRelativePath);

			SharedLibFileName = "libLiteRt.so";
			string SharedLibSrcPath = Path.Combine(LiteRtPlatformPath, SharedLibFileName);

			PublicRuntimeLibraryPaths.Add(LiteRtPlatformPath);
			RuntimeDependencies.Add(SharedLibSrcPath);
			PublicAdditionalLibraries.Add(SharedLibSrcPath);
		}

		if (SharedLibFileName != "UNSUPPORTED_PLATFORM")
		{
			PublicDefinitions.Add("LITERT_SHAREDLIB_PATH=" + Path.Combine(LiteRtPlatformRelativePath, SharedLibFileName).Replace('\\', '/'));
			PublicDefinitions.Add("WITH_NNE_RUNTIME_LITERT=1");
		}
		else
		{
			PublicDefinitions.Add("WITH_NNE_RUNTIME_LITERT=0");
		}
	}
}
