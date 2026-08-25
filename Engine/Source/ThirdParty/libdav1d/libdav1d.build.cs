// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class LibDav1d : ModuleRules
{
	protected virtual bool bHaveLibDav1d
    {
        get
        {
            return (Target.Platform == UnrealTargetPlatform.Win64 && Target.Architecture != UnrealArch.Arm64)
                || (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix) && Target.Architecture != UnrealArch.Arm64);
        }
    }

	protected virtual string LibraryVersion { get { return "v1.5.1"; } }
	protected virtual string RootDirectory { get { return Target.UEThirdPartySourceDirectory; } }

	protected virtual string LibDav1dIncludePath { get { return Path.Combine(RootDirectory, "libdav1d", LibraryVersion, "include"); } }
	protected virtual string LibDav1dLibraryPath { get { return Path.Combine(RootDirectory, "libdav1d", LibraryVersion, "lib"); } }

	public LibDav1d(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

        if (bHaveLibDav1d)
        {
			PublicDefinitions.Add("WITH_LIBDAV1D_AV1_DECODER=1");
            if (Target.Platform == UnrealTargetPlatform.Win64 && Target.Architecture != UnrealArch.Arm64)
		    {
			    string Config = "Release";
			    string PlatformSubdir = Target.Architecture == UnrealArch.Arm64 ? "WinArm64" : "Win64";
			    PublicAdditionalLibraries.Add(Path.Combine(LibDav1dLibraryPath, PlatformSubdir, Config, "libdav1d.a"));
		    }
            else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix) && Target.Architecture != UnrealArch.Arm64)
		    {
			    string PlatformSubdir = Target.Architecture.LinuxName;
			    PublicAdditionalLibraries.Add(Path.Combine(LibDav1dLibraryPath, "Linux", PlatformSubdir, "libdav1d.a"));
		    }
    	    PublicSystemIncludePaths.Add(LibDav1dIncludePath);
        }
        else
        {
			PublicDefinitions.Add("WITH_LIBDAV1D_AV1_DECODER=0");
        }
	}
}
