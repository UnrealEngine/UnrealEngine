// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class AudioCQTests : ModuleRules
{
	public AudioCQTests(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Resonance Audio's aligned allocator is header only, so this needs the include
		// path but not a dependency on the ResonanceAudio module.
		PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Plugins", "Runtime", "ResonanceAudio", "Source", "ResonanceAudio", "Private", "ResonanceAudioLibrary", "resonance_audio"));

		PrivateDependencyModuleNames.AddRange(
			new string[] {
					"AudioExtensions",
					"AudioLinkEngine",
					"AudioMixer",
					"Core",
					"CoreUObject",
					"CQTest",
					"Engine",
					"MetasoundEngine",
					"MetasoundFrontend",
					"MetasoundGenerator",
					"MetasoundGraphCore",
					"SignalProcessing",
					"SoundFieldRendering",
				 }
			);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
						"AudioEditor",
						"UnrealEd",
					 }
				);
		}

		PrivateIncludePathModuleNames.Add("TargetPlatform");
	}
}
