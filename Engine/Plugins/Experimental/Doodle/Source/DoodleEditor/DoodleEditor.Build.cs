// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DoodleEditor : ModuleRules
{
    public DoodleEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
        bAllowUETypesInNamespaces = true;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "DoodleSlate",
                "Slate",
                "SlateCore",
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "Analytics",
                "AnalyticsET",
                "AppFramework",
                "ApplicationCore",
                "AssetRegistry",
                "AssetTools",
                "ContentBrowser",
                "ContentBrowserData",
                "DeveloperSettings",
                "Doodle",
                "EditorStyle",
                "Engine",
                "ImageCore",
                "LevelEditor",
                "Projects",
                "RenderCore",
                "ToolMenus",
                "UMG",
                "UnrealEd",
                "InputCore",
                "WorldBookmark",
            }
        );
    }
}
