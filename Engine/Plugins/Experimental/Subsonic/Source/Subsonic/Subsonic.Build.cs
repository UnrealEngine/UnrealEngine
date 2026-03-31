// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class Subsonic : ModuleRules
{
	public Subsonic(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AudioMixerCore",
				"Core",
				"GameplayTags",
				"PropertyBindingUtils"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AudioExtensions",
				"AudioMixer",
				"CoreUObject",
				"Engine",
				"MetasoundEngine",
				"MetasoundFrontend",
				"MetasoundGenerator",
				"MetasoundGraphCore",
				"SignalProcessing",
			}
		);

		bAllowUETypesInNamespaces = true;
	}
}
