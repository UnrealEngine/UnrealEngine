// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EditorAccessibilityGuide : ModuleRules
{
	public EditorAccessibilityGuide(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] {
			"AsyncFunctionResult", "Core", "CoreUObject", "EditorSubsystem", "Engine", "InputCore", "LevelEditor",
			"PropertyEditor", "SceneOutliner", "Settings", "Slate", "SlateCore", "ToolMenus", "ToolsetCore",
			"SlateInspectorToolset", "ToolsetRegistry", "UnrealEd", "WidgetFinder", "WidgetHelper"
		});
	}
}
