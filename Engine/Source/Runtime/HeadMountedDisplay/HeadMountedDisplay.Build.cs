// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class HeadMountedDisplay : ModuleRules
{
    public HeadMountedDisplay(ReadOnlyTargetRules Target) : base(Target)
	{
        PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
                "InputCore",
                "RHI",
                "RenderCore",
                "EngineSettings",
            }
        );

        if (Target.Type != TargetType.Server)
        {
            PrivateDependencyModuleNames.Add("Renderer");
        }
	}
}
