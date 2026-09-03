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
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "AppFramework",
                "AssetRegistry",
                "AssetTools",
                "DeveloperSettings",
                "EditorStyle",
                "Engine",
                "Doodle",
                "DoodleSlate",
                "ImageCore",
                "LevelEditor",
                "Projects",
                "RenderCore",
                "SlateCore",
                "Slate",
                "ToolMenus",
                "UMG",
                "UnrealEd",
                "InputCore",
                "WorldBookmark",
            }
        );
    }
}
