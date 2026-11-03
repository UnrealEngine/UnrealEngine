// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class TmvMediaEditor : ModuleRules
	{
		public TmvMediaEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"ApplicationCore",
					"AssetRegistry",
					"AssetTools",
					"AsyncFunctionResult",
					"ContentBrowser",
					"ContentBrowserData",
					"Core",
					"CoreUObject",
					"DesktopWidgets",
					"EditorSubsystem",
					"EditorWidgets",
					"Engine",
					"InputCore",
					"MediaAssets",
					"Projects",
					"PropertyEditor",
					"RenderCore",
					"RHI",
					"Slate",
					"SlateCore",
					"TmvMedia",
					"ToolMenus",
					"UnrealEd",
					"WorkspaceMenuStructure",
				});
		}
	}
}
