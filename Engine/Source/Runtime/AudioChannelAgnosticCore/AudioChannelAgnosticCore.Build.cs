// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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