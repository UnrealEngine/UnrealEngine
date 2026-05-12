// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MediaProfileEditor : ModuleRules
{
    public MediaProfileEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "CoreUObject",
                "Engine",
                "MediaAssets",
                "MediaIOCore",
                "MediaProfile",
                "Projects",
                "PropertyEditor",
                "Slate",
                "SlateCore",
                "UnrealEd"
            }
        );
    }
}