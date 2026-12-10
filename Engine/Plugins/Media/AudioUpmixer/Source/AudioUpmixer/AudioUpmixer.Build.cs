// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
