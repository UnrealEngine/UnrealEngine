// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class InterchangeEditorPipelines : ModuleRules
	{
		public InterchangeEditorPipelines(ReadOnlyTargetRules Target) : base(Target)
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
					"AssetDefinition",
					"AssetRegistry",
					"AssetTools",
					"BlueprintGraph",
					"ContentBrowser",
					"ContentBrowserData",
					"EngineAssetDefinitions",
					"EditorFramework",
					"EditorScriptingUtilities",
					"InputCore",
					"InterchangeEditor",
					"InterchangePipelines",
					"InterchangeNodes",
					"MainFrame",
					"Projects",
					"PropertyEditor",
					"RenderCore",
					"RHI",
					"Slate",
					"SlateCore",
					"ToolWidgets",
					"UnrealEd",

					// TODO: Remove
					"InterchangeImport",
					"InterchangeCommonParser",
					"InterchangeFbxParser",
				}
			);
		}
	}
}
