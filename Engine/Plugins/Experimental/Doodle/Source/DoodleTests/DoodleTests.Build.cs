// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DoodleTests : ModuleRules
{
    public DoodleTests(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "AutomationTest",
                "Core",
                "CoreUObject",
                "Doodle",
                "DoodleEditor",
                "DoodleSlate",
                "Engine",
                "GeometryAlgorithms",
                "GeometryCore",
                "ImageCore",
                "Slate",
                "SlateCore",
            }
        );
    }
}
