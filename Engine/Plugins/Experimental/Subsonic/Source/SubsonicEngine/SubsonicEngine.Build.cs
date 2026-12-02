// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SubsonicEngine : ModuleRules
{
	public SubsonicEngine(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AudioMixerCore",
				"Core",
				"CoreUObject",
				"Engine",
				"SubsonicCore",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AudioExtensions",
				"AudioMixer",
				"AudioModulation",
				"MetasoundEngine",
				"MetasoundFrontend",
				"MetasoundGenerator",
				"MetasoundGraphCore",
				"PropertyBindingUtils",
				"SignalProcessing",
			}
		);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry",
					"SlateCore"
				}
			);
		}


		bAllowUETypesInNamespaces = true;
	}
}
