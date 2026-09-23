// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class StatusBar : ModuleRules
{
	public StatusBar(ReadOnlyTargetRules Target)
		 : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"EditorFramework",
				"EditorSubsystem",
				"Engine",
				"InputCore",
				"Slate",
				"SlateCore",
				"InputCore",
				"EditorFramework",
				"SourceControlWindows",
				"UnsavedAssetsTracker",
				"ToolMenus",
				"ToolWidgets",
				"AssetTools",
				"SourceControl",
				"TypedElementFramework"
			});

		DynamicallyLoadedModuleNames.AddRange(
			new string[] {
				"MainFrame",
				"OutputLog",
				"ContentBrowser", 
			});

		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"MainFrame",
				"OutputLog",
				"ContentBrowser",
				"LevelEditor",
			});
	}
}
