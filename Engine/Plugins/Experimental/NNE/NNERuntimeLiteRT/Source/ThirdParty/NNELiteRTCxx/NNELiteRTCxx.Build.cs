// Copyright Epic Games, Inc. All Rights Reserved.

// LiteRT C++ wrapper, pre-compiled per-platform via BuildForUE scripts. Static lib (not a UE DLL module)
// because consumer translation units inline-expand wrapper internals -- litert::*Options destructors and Lrt* helpers
// must live in the consumer's binary, not behind a DLL boundary.

using System.IO;
using UnrealBuildTool;

public class NNELiteRTCxx : ModuleRules
{
	public NNELiteRTCxx(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		PublicSystemIncludePaths.Add(ModuleDirectory);

		PublicDependencyModuleNames.AddRange(new[]
		{
			"NNELiteRT",
			"NNELiteRTAbseil",
		});

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			// windows.h hygiene: NOMINMAX keeps its max-macro from clobbering std::max in
			// litert_tensor_buffer_requirements.h; WIN32_LEAN_AND_MEAN trims the windows.h include.
			PublicDefinitions.AddRange(new[]
			{
				"NOMINMAX",
				"WIN32_LEAN_AND_MEAN",
			});

			PublicAdditionalLibraries.Add(Path.Combine(ModuleDirectory, "2.1.5", "lib", "Win64", "Release", "NNELiteRTCxx.lib"));
		}
		else if (Target.Platform == UnrealTargetPlatform.Android)
		{
			PublicAdditionalLibraries.Add(Path.Combine(ModuleDirectory, "2.1.5", "lib", "Android", "ARM64", "Release", "libNNELiteRTCxx.a"));
		}
		else if (Target.Platform == UnrealTargetPlatform.Linux || Target.Platform == UnrealTargetPlatform.LinuxArm64)
		{
			string LinuxArch = Target.Platform == UnrealTargetPlatform.LinuxArm64 ? "aarch64-unknown-linux-gnueabi" : "x86_64-unknown-linux-gnu";
			PublicAdditionalLibraries.Add(Path.Combine(ModuleDirectory, "2.1.5", "lib", "Linux", LinuxArch, "Release", "libNNELiteRTCxx.a"));
		}
	}
}
