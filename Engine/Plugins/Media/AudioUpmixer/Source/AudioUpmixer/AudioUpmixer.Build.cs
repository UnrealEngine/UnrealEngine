// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioUpmixer : ModuleRules
{
	public AudioUpmixer(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Media",
			}
		);

		PrivateDependencyModuleNames.Add("SignalProcessing");

		// Lets modules that depend on this one check at compile time whether the upmixer is available.
		PublicDefinitions.Add("AUDIO_UPMIXER_DSP_ENABLED=1");
	}
}
