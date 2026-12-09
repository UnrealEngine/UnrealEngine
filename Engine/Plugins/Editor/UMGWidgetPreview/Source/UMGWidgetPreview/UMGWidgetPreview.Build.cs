// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
