// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class InterchangeImportDialog : ModuleRules
	{
		public InterchangeImportDialog(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"InterchangeCore",
					"InterchangeEngine"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetTools",
					"ContentBrowser",
					"ContentBrowserData",
					"EditorFramework",
					"InputCore",
					"InterchangeEditor",
					"InterchangeEditorPipelines",
					"InterchangeFactoryNodes",
					"InterchangePipelines",
					"InterchangeNodes",
					"MainFrame",
					"PropertyEditor",
					"SceneOutliner",
					"Slate",
					"SlateCore",
					"ToolWidgets",
					"UnrealEd",
				}
			);
		}
	}
}
