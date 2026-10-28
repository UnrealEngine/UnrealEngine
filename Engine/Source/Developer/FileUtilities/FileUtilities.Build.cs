// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class FileUtilities : ModuleRules
{
	public FileUtilities(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(new string[] { "Core" });

		// ZipArchiveWriter.cpp compiles its libzip path under WITH_ENGINE, not just editor targets.
		if (Target.bCompileAgainstEngine || Target.bCompileAgainstEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[] { "libzip" });
		}
	}
}
