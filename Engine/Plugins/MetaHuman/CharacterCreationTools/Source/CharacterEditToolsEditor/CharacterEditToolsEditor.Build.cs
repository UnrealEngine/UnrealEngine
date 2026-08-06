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
			"Engine",
			"InteractiveToolsFramework",
			"CharacterEditTools",
			"Slate",
			"SlateCore",
			"WidgetRegistration",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",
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
		});
	}
}
