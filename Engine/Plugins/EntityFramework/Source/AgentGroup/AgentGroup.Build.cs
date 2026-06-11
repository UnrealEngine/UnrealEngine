// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AgentGroup : ModuleRules
{
    public AgentGroup(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
        
        SetupVerse("/Verse.org/AgentGroup", VerseScope.PublicAPI);

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "Verse",
                "VerseNative",
                "VerseSimulation"
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "CoreUObject",
                "Entity",
				"EntitySimulation",
				"Solaris",
                "uLangCore",
				"VerseEngine",
            }
        );
    }
}