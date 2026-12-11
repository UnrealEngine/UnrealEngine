// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
			"RenderCore",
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
