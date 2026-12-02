// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UMGWidgetPreview : ModuleRules
{
	public UMGWidgetPreview(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"EditorSubsystem",
				"ToolsetCore",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AdvancedPreviewScene",
				"AssetDefinition",
				"AssetTools",
				"BlueprintGraph",
				"ContentBrowser",
				"Core",
				"CoreUObject",
                "DataValidation",
				"EditorViewport",
				"Engine",
				"FieldNotification",
				"InputCore",
				"MessageLog",
				"Projects",
				"PropertyEditor",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"UMG",
				"UMGEditor",
				"UnrealEd",
			});
	}
}
