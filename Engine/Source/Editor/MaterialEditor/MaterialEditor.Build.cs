// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class MaterialEditor : ModuleRules
{
	public MaterialEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PrivateIncludePaths.AddRange(
			new string[] {
			}
		);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AsyncFunctionResult",
				"EditorSubsystem"
			}
		);

		PrivateIncludePathModuleNames.AddRange(
			new string[]
			{
				"AssetTools",
				"DetailCustomizations",
				"EditorWidgets",
				"ImageWrapper",
				"MessageLog",
				"MaterialShaderQualitySettings",
				"Settings",
				"WorkspaceMenuStructure"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
                "AppFramework",
				"CommonMenuExtensions",
				"ContentBrowser",
				"ContentBrowserData",
				"Core",
				"CoreUObject",
				"ApplicationCore",
				"InputCore",
				"Engine",
				"Slate",
				"SlateCore",
                "EditorStyle",
				"RenderCore",
				"RHI",
				"Renderer",
                "MaterialUtilities",
                "PropertyEditor",
				"EditorFramework",
				"EditorViewport",
				"UnrealEd",
				"BlueprintGraph",
				"DeveloperToolSettings",
				"GraphEditor",
                "AdvancedPreviewScene",
                "Projects",
                "AssetRegistry",
				"ToolMenus",
				"ToolWidgets",
				"MainFrame",
				"Landscape",
				"Kismet", // for rich diffing machinery which was mostly implemented in the kismet module
				"SourceControl",
				"ImageCore",
				"PhysicsCore"
            }
        );

		DynamicallyLoadedModuleNames.AddRange(
			new string[] {
				"AssetTools",
				"SceneOutliner",
				"ClassViewer",
				"WorkspaceMenuStructure"
			}
		);
	}
}
