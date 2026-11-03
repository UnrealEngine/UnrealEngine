// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class Doodle : ModuleRules
{
    public Doodle(ReadOnlyTargetRules Target) : base(Target)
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
                "GeometryAlgorithms",
                "GeometryCore",
            }
        );
    }
}
