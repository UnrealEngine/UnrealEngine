// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CharacterEditTools : ModuleRules
{
	public CharacterEditTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"DeveloperSettings",
			"CharacterEditState",
			"MetaHumanCharacterPalette",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"IKRig",
			"SlateCore",
		});

		// Appearances own an editor-only bake configuration.
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("MaterialBakeTool");
		}
	}
}
