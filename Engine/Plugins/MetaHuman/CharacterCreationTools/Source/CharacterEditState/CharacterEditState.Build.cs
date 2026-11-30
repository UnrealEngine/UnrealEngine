// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CharacterEditState : ModuleRules
{
	public CharacterEditState(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"ImageCore",
			"MetaHumanCharacterPalette",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ImageWrapper",
		});
	}
}
