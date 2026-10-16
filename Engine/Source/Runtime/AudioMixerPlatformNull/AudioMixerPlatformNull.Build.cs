// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioMixerPlatformNull : ModuleRules
{
	public AudioMixerPlatformNull(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AudioMixer",
				"AudioMixerCore",
				"Core",
				"Engine",
		});
	}
}
