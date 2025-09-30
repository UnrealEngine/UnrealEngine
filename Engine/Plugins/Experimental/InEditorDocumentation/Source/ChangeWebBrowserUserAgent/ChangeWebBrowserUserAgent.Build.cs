// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ChangeWebBrowserUserAgent : ModuleRules
{
    public ChangeWebBrowserUserAgent(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(new[]
        {
            "Core",
            // add public deps here
        });

        PrivateDependencyModuleNames.AddRange(new[]
        {
            "WebBrowser",
            "Engine",
            // add private deps here (InputCore, Projects, etc.)
        });
    }
}