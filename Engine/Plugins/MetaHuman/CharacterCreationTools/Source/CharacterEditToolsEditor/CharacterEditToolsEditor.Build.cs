// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class CharacterEditToolsEditor : ModuleRules
{
	public CharacterEditToolsEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"DetailCustomizations",
			"DataHierarchyEditor",
			"EditorWidgets",
			"Engine",
			"InteractiveToolsFramework",
			"CharacterEditTools",
			"CharacterEditState",
			"MetaHumanCharacterPalette",
			"UnrealEd",
			"Slate",
			"SlateCore",
			"WidgetRegistration",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"DeveloperSettings",
			"Projects",
			"ToolMenus",
			"CommonMenuExtensions",
			"RenderCore",
			"InputCore",
			"PropertyEditor",
			"ToolWidgets",
			"AppFramework",
			"AssetTools",
			"ContentBrowser",
			"ImageCore",
			"StructUtilsEditor",
			"BlueprintGraph",
			"KismetWidgets",
			"MessageLog",
		});
	}
}
