// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class GraphEditor : ModuleRules
{
	public GraphEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		// Enable truncation warnings in this module
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		PublicIncludePathModuleNames.AddRange(
            [
				"ClassViewer",
				"StructViewer",
			]
        );

		PrivateDependencyModuleNames.AddRange(
			new string[] {
                "AppFramework",
				"Core",
				"CoreUObject",
				"Engine",
                "InputCore",
				"Slate",
				"SlateCore",
                
				"EditorWidgets",
				"EditorFramework",
				"EditorStyle",
				"UnrealEd",
				"DeveloperToolSettings",
				"AssetRegistry",
				"KismetWidgets",
				"Documentation",
				"PropertyEditor",
				"RenderCore",
				"RHI",
				"ToolMenus",
				"ToolWidgets",
			}
		);

		DynamicallyLoadedModuleNames.AddRange(
			new string[] {
				"ContentBrowser",
				"ClassViewer",
				"StructViewer",
			}
		);
	}
}
