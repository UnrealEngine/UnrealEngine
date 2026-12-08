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
			"AsyncFunctionResult", // ScriptRunPipeline returns an async result
			"Core",
			"CoreUObject",
			"DetailCustomizations",
			"DataHierarchyEditor",
			"EditorWidgets",
			"Engine",
			"ImageCore",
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
			"ApplicationCore",
			"DeveloperSettings",
			"Projects",
			"ToolMenus",
			"CommonMenuExtensions",
			"RenderCore",
			"InputCore",
			"PropertyEditor",
			"ToolWidgets",
			"AppFramework",
			"AssetRegistry",
			"AssetTools",
			"ContentBrowser",
			"ContentBrowserData",
			"StructUtilsEditor",
			"BlueprintGraph",
			"KismetWidgets",
			"MessageLog",
			"RHI",
			"UMG",
			"MaterialBakeTool",
			"TextureSynthesis",
			"TextureSynthesisCore",
		});
	}
}
