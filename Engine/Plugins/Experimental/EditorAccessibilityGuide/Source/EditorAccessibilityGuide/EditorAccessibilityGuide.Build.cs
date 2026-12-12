// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EditorAccessibilityGuide : ModuleRules
{
	public EditorAccessibilityGuide(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] {
			"Core", "CoreUObject", "EditorSubsystem", "Engine", "InputCore", "LevelEditor",
			"SceneOutliner", "Settings", "Slate", "SlateCore", "ToolMenus", "ToolsetCore",
			"SlateInspectorToolset", "ToolsetRegistry", "UnrealEd", "WidgetHelper"
		});
	}
}
