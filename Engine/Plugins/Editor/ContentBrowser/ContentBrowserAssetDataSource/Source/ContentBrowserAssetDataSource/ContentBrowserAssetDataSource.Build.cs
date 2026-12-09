// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class ContentBrowserAssetDataSource : ModuleRules
	{
		public ContentBrowserAssetDataSource(ReadOnlyTargetRules Target) : base(Target)
		{
			ShortName = "CBAssetDataSource";

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"ContentBrowserData",
				}
			);

			PublicIncludePathModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetDefinition",
					"ApplicationCore",
					"AssetRegistry",
					"DeveloperToolSettings",
					"AssetTools",
					"CollectionManager",
					"ContentBrowser",
					"Engine",
					"EditorFramework",
					"UnrealEd",
					"BlueprintGraph",
					"PropertyEditorToolkit",
					"EditorWidgets",
					"Projects",
					"ToolMenus",
					"ToolWidgets",
					"Slate",
					"SlateCore",
					"InputCore",
					"Json",
					"SourceControl",
					"SourceControlWindows",
					"TypedElementFramework",
					"TypedElementRuntime",
				}
			);

			// This module needs AutoRTFM so disable the auto disable since its in a plugin.
			// The call to the delegate `OnObjectPropertyChanged` calls into here.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
		}
	}
}
