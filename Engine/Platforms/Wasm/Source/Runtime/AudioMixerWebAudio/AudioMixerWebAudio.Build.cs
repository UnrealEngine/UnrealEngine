// Copyright Epic Games, Inc. All Rights Reserved.
// The browser's audio device, a WebAudio AudioWorklet fed from a ring in wasm memory.

using UnrealBuildTool;

public class AudioMixerWebAudio : ModuleRules
{
	public AudioMixerWebAudio(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.Add("TargetPlatform");
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "AudioMixer", "AudioMixerCore" });
	}
}
