// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CharacterEditInteractiveTools : ModuleRules
{
	public CharacterEditInteractiveTools(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InteractiveToolsFramework",
			"CharacterEditState",
			"CharacterEditTools",
			"MetaHumanCharacterPalette",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"EditorInteractiveToolsFramework",
			"InputCore",
			"PropertyEditor",
			"CharacterEditToolsEditor",
			"Slate",
			"SlateCore",
			"UnrealEd",
			"EditorFramework",
			"AssetRegistry",
			"ContentBrowser",
			"EditorWidgets",
			"StructUtilsEditor",
			"DataHierarchyEditor",
			"OutputLog",
		});
	}
}
