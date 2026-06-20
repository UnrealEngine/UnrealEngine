// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class DataHierarchyEditor : ModuleRules
{
    public DataHierarchyEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core", 
                "CoreUObject",
                "EditorWidgets",
                "SlateCore"
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "EditorFramework",
                "Engine",
                "Slate",
                "UnrealEd",
                "ToolMenus",
				"ToolWidgets",
                "InputCore"
            }
        );
    }
}