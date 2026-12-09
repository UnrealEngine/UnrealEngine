// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

// The browser's audio device: a WebAudio AudioWorklet fed from a ring in wasm memory.
public class AudioMixerWebAudio : ModuleRules
{
	public AudioMixerWebAudio(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.Add("TargetPlatform");
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "AudioMixer", "AudioMixerCore" });

		// The page side, linked with --js-library (WasmToolChain)
		PublicAdditionalLibraries.Add(Path.Combine(ModuleDirectory, "Private", "AudioMixerWebAudio.js"));
	}
}
