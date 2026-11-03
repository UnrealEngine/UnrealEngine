// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.5): the browser's audio device, a WebAudio AudioWorklet fed from a ring in wasm memory.

using UnrealBuildTool;

public class AudioMixerWebAudio : ModuleRules
{
	public AudioMixerWebAudio(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.Add("TargetPlatform");
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "AudioMixer", "AudioMixerCore" });
	}
}
