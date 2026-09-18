// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DoodleMovieScene : ModuleRules
{
    public DoodleMovieScene(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
        bAllowUETypesInNamespaces = true;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "Doodle",
                "MovieScene",
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "Engine",
            }
        );

        if (Target.Type == TargetRules.TargetType.Editor)
        {
            PublicDependencyModuleNames.AddRange(
                new string[]
                {
                    "SlateCore",
                }
            );
        }
    }
}
