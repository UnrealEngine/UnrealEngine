// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class Perforce : ModuleRules
{
	public Perforce(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		if (Target.Platform == UnrealTargetPlatform.Win64 && OpenSSL.TargetUsesOpenSSL3(Target))
		{
			// P4API links OpenSSL statically from whatever the target supplies, so a
			// build is only valid for the OpenSSL version it was compiled against.
			// Perforce publishes each release per OpenSSL series; source.txt in this
			// folder records the packages and their checksums. The headers ship with
			// the libraries because they differ between patch releases, which is
			// also why each architecture has its own folder: Perforce does not
			// publish both at the same patch level.
			string PlatformDir = Target.Architecture == UnrealArch.Arm64 ? "WinArm64" : "Win64";
			string P4APIPath = Path.Combine(Target.UEThirdPartySourceDirectory, "Perforce", "p4api-2025.1", PlatformDir, OpenSSL.GetDependentLibrarySubdirectory(Target));

			PublicSystemIncludePaths.Add(Path.Combine(P4APIPath, "include"));

			string ConfigPath = (Target.Configuration == UnrealTargetConfiguration.Debug && Target.bDebugBuildsActuallyUseDebugCRT) ? "Debug" : "Release";
			string LibFolder = Path.Combine(P4APIPath, "lib", Target.Architecture.WindowsLibDir, ConfigPath);
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libclient.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "librpc.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libsupp.lib"));

			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4api.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4script.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4script_c.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4script_curl.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4script_sqlite.lib"));

			// The curl bundled in libp4api seeds its random numbers through BCrypt.
			PublicSystemLibraries.Add("bcrypt.lib");
		}
		else if (Target.Platform == UnrealTargetPlatform.Linux && OpenSSL.TargetUsesOpenSSL3(Target))
		{
			// As above: one P4API per OpenSSL series, recorded in source.txt. This is
			// Perforce's glibc2.3 package, the only Linux build that does not depend
			// on GCC's libstdc++ (see source.txt).
			string P4APIPath = Path.Combine(Target.UEThirdPartySourceDirectory, "Perforce", "p4api-2025.1", "Linux", OpenSSL.GetDependentLibrarySubdirectory(Target));

			PublicSystemIncludePaths.Add(Path.Combine(P4APIPath, "include"));

			string LibFolder = Path.Combine(P4APIPath, "lib");
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libclient.a"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "librpc.a"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libsupp.a"));

			// P4API links OpenSSL from the target, which on Linux comes through SSL.
			PrivateDependencyModuleNames.Add("SSL");
		}
		else if (Target.Platform == UnrealTargetPlatform.Win64 && Target.Architecture != UnrealArch.Arm64)
		{
			// SDK downloaded at http://ftp.perforce.com/perforce/r21.2/bin.ntx64/p4api_vs2015_dyn_openssl1.1.1.zip
			string Windows_P4APIPath = Target.UEThirdPartySourceDirectory + "Perforce/p4api-2021.2/";

			string PlatformSubdir = Target.Platform.ToString();
			string VisualStudioVersionFolder = "VS" + Target.WindowsPlatform.GetVisualStudioCompilerVersionName();

			string IncludeFolder = Path.Combine(Windows_P4APIPath, "Include", PlatformSubdir, VisualStudioVersionFolder);
			PublicSystemIncludePaths.Add(IncludeFolder);

			string ConfigPath = (Target.Configuration == UnrealTargetConfiguration.Debug && Target.bDebugBuildsActuallyUseDebugCRT) ? "Debug" : "Release";
			string LibFolder = Path.Combine(Windows_P4APIPath, "Lib", PlatformSubdir, VisualStudioVersionFolder, ConfigPath);
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libclient.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "librpc.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libsupp.lib"));
			
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4api.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4script.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4script_c.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4script_curl.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4script_sqlite.lib"));
		}
		else if (Target.Platform == UnrealTargetPlatform.Win64 && Target.Architecture == UnrealArch.Arm64)
		{
			string Windows_P4APIPath = Target.UEThirdPartySourceDirectory + "Perforce/p4api-2025.1/";

			string PlatformSubdir = Target.Platform.ToString();

			string IncludeFolder = Path.Combine(Windows_P4APIPath, PlatformSubdir, "Include");
			PublicSystemIncludePaths.Add(IncludeFolder);

			string LibFolder = Path.Combine(Windows_P4APIPath, PlatformSubdir, "Lib", Target.Architecture.WindowsLibDir);
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libclient.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "librpc.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libsupp.lib"));
			
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4api.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4script.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4script_c.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4script_curl.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibFolder, "libp4script_sqlite.lib"));
		}
		else
		{
			string LibFolder = "Lib/";
			string IncludeName = "Include";
			string IncludeSuffix = "";
			string LibPrefix = "";
			string LibPostfixAndExt = ".";
			string P4APIPath = Target.UEThirdPartySourceDirectory + "Perforce/p4api-2015.2/";

			if (Target.Platform == UnrealTargetPlatform.Mac)
			{
				// the Mac libs are universal libs built from source
				P4APIPath = Target.UEThirdPartySourceDirectory + "Perforce/p4api-2022.1/";
				LibFolder += "Mac";
				IncludeSuffix += "/Mac";
			}
			else if (Target.Platform == UnrealTargetPlatform.Linux)
			{
				P4APIPath = Target.UEThirdPartySourceDirectory + "Perforce/p4api-2018.1/";
				LibFolder += "Linux";
				IncludeSuffix += "/Linux";
			}

			LibPrefix = P4APIPath + LibFolder + "/";
			LibPostfixAndExt = ".a";

			PublicSystemIncludePaths.Add(P4APIPath + IncludeName + IncludeSuffix);
			PublicAdditionalLibraries.Add(LibPrefix + "libclient" + LibPostfixAndExt);

			if (Target.Platform != UnrealTargetPlatform.Win64 && Target.Platform != UnrealTargetPlatform.Mac)
			{
				PrivateDependencyModuleNames.Add("SSL");
			}

			if (Target.Platform == UnrealTargetPlatform.Mac)
			{
				PublicAdditionalLibraries.Add(LibPrefix + "libp4api" + LibPostfixAndExt);
				PublicAdditionalLibraries.Add(LibPrefix + "libp4script" + LibPostfixAndExt);
				PublicAdditionalLibraries.Add(LibPrefix + "libp4script_c" + LibPostfixAndExt);
				PublicAdditionalLibraries.Add(LibPrefix + "libp4script_curl" + LibPostfixAndExt);
				PublicAdditionalLibraries.Add(LibPrefix + "libp4script_sqlite" + LibPostfixAndExt);
			}

			PublicAdditionalLibraries.Add(LibPrefix + "librpc" + LibPostfixAndExt);
			PublicAdditionalLibraries.Add(LibPrefix + "libsupp" + LibPostfixAndExt);
		}
	}
}
