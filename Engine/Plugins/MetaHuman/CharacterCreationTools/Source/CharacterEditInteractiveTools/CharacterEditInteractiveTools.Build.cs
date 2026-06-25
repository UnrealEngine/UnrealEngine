// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CharacterEditInteractiveTools : ModuleRules
{
	public CharacterEditInteractiveTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InteractiveToolsFramework",
			"CharacterEditState",
			"CharacterEditTools",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"EditorInteractiveToolsFramework",
			"InputCore",
			"PropertyEditor",
			"CharacterEditToolsEditor",
		});
	}
}
