// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AudioChannelAgnosticCore : ModuleRules
{
	public AudioChannelAgnosticCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Disable warnings of Experimental API
		bValidateExperimentalApi = false;
		
		// CoreUObject for the ESpeakerShortNames UENUM.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"SignalProcessing",
			}
		);

		// We want to use enum definitions in AudioMixer without an Engine dependency.
		PublicIncludePathModuleNames.AddRange(
			new string[]
			{
				"AudioMixer"
			}
		);
		
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"SignalProcessing",
			}
		);
	}
}