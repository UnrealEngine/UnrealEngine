// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class PropertyEditor : ModuleRules
{
	public PropertyEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PublicDependencyModuleNames.AddRange([
			"EditorConfig",
			"EditorFramework",
			"TypedElementFramework",
		]);

		PublicIncludePathModuleNames.AddRange([
			"WidgetRegistration",
		]);

		PrivateIncludePathModuleNames.AddRange([
			"MainFrame",
            "AssetRegistry",
            "AssetTools",
			"ClassViewer",
			"StructViewer",
			"ContentBrowser",
		]);

		PrivateDependencyModuleNames.AddRange([
            "AppFramework",
			"AssetDefinition",
			"Core",
			"CoreUObject",
			"ApplicationCore",
			"EditorStyle",
			"Engine",
			"InputCore",
			"Slate",
			"SlateCore",
			"EditorWidgets",
			"DesktopPlatform",
			"Projects",
			"PropertyPath",
			"ToolWidgets",
			"WidgetRegistration",
			"Json",
			"ToolMenus",
			"SourceControl",
        ]);


		DynamicallyLoadedModuleNames.AddRange([
			"ConfigEditor",
			"AssetRegistry",
			"AssetTools",
			"ClassViewer",
			"StructViewer",
			"ContentBrowser",
			"MainFrame",
		]);
	}
}
