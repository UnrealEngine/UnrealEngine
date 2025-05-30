// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class LibWebM : ModuleRules
{
    protected readonly string Version = "1.0.0.27";
    protected string VersionPath { get => Path.Combine(ModuleDirectory, Version); }
    protected string LibraryPath { get => Path.Combine(VersionPath, "lib"); }
    protected string LibraryName { get => Target.Platform.IsInGroup(UnrealPlatformGroup.Windows) ? "libwebm.lib" : (Target.LinkType == TargetLinkType.Monolithic ? "libwebm.a" : "libwebm_fPIC.a"); }
    protected string BuildConfig { get => Target.Configuration == UnrealTargetConfiguration.Debug ? "Debug" : "Release"; }

	public LibWebM(ReadOnlyTargetRules Target) : base(Target)
	{
        Type = ModuleType.External;

        PublicSystemIncludePaths.Add(VersionPath);

		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
        {
            PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, "Win64", Target.Architecture.WindowsLibDir, BuildConfig, LibraryName));
        }
		else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
        {
            PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, "Unix", Target.Architecture.LinuxName, LibraryName));
        }
		else if (Target.Platform == UnrealTargetPlatform.Mac)
        {
            PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, "Mac", LibraryName));
        }
	}
}
