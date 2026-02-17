// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class GDKPackageChunkInstall : ModuleRules
{
    public GDKPackageChunkInstall(ReadOnlyTargetRules Target) : base(Target)
    {
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			BinariesSubFolder = "GDK";
		}

        PrivateDependencyModuleNames.AddRange(
            new string[] 
            {
                "Core",
				"GRDK",
                "GDKPackageManifest",
				"GDKRuntime",
            }
        );
    }
}