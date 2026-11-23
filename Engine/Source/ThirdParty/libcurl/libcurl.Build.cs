// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class libcurl : ModuleRules
{
	private readonly bool bDebugMode = false;
	public libcurl(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		PublicDefinitions.Add("WITH_LIBCURL=1");
		PublicDefinitions.Add("CURL_STATICLIB=1");
		if (Target.Configuration == UnrealTargetConfiguration.Test || Target.Configuration == UnrealTargetConfiguration.Shipping)
		{
			bDebugMode = false;
		}
		
		if (bDebugMode)
		{
			PublicDefinitions.Add("LIBCURL_EXTERNAL_ASSERT_HANDLER=1");
		}

		string LibCurlPath = Target.UEThirdPartySourceDirectory + "libcurl/8.17.0/";
		PublicSystemIncludePaths.Add(Path.Combine(LibCurlPath, "include"));

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
		{
			// One build per OpenSSL version; see the Windows branch below.
			string OpenSSLSubdir = OpenSSL.GetDependentLibrarySubdirectory(Target);

			if (bDebugMode)
			{
				PublicAdditionalLibraries.Add(Path.Combine(LibCurlPath, "lib", "Unix", Target.Architecture.LinuxName, "Debug", OpenSSLSubdir, "libcurl-d.a"));
			}
			else
			{
				PublicAdditionalLibraries.Add(Path.Combine(LibCurlPath, "lib", "Unix", Target.Architecture.LinuxName, "Release", OpenSSLSubdir, "libcurl.a"));
			}
		}
		else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Android))
		{
			string[] Architectures = new string[] {
				"ARM64",
				"x64",
			};

			// One build per OpenSSL version; see the Windows branch below.
			string OpenSSLSubdir = OpenSSL.GetDependentLibrarySubdirectory(Target);

			foreach(var Architecture in Architectures)
			{
				if (bDebugMode)
				{
					PublicAdditionalLibraries.Add(Path.Combine(LibCurlPath, "lib", "Android", Architecture, "Debug", OpenSSLSubdir, "libcurl-d.a"));
				}
				else
				{
					PublicAdditionalLibraries.Add(Path.Combine(LibCurlPath, "lib", "Android", Architecture, "Release", OpenSSLSubdir, "libcurl.a"));
				}
			}
		}
		else if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			if (bDebugMode)
			{
				PublicAdditionalLibraries.Add(Path.Combine(LibCurlPath, "lib", "Mac", "Debug", "libcurl-d.a"));
			}
			else
			{
				PublicAdditionalLibraries.Add(Path.Combine(LibCurlPath, "lib", "Mac", "Release", "libcurl.a"));
			}

			PublicFrameworks.Add("SystemConfiguration");
		}
		else if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows) && !Target.WindowsPlatform.bUseXCurl)
		{
			string PlatformSubdir = "Win64";
			if (Target.Architecture == UnrealArch.Arm64)
			{
				// BuildForUE puts the arm64 in <Platform>/<Arch>
				PlatformSubdir = Path.Combine(PlatformSubdir, "arm64");
			}

			// libcurl is compiled against OpenSSL's headers, so a build is only valid
			// for the OpenSSL version it was built with. Keeping one per version under
			// its own folder means switching OpenSSL is a change in OpenSSL.Build.cs
			// rather than a rebuild of this library. Empty for everything still on
			// 1.1.1t - those builds stay where they have always been.
			string OpenSSLSubdir = OpenSSL.GetDependentLibrarySubdirectory(Target);

			if (bDebugMode)
			{
				PublicAdditionalLibraries.Add(Path.Combine(LibCurlPath, "lib", PlatformSubdir, "Debug", OpenSSLSubdir, "libcurl-d.lib"));
			}
			else
			{
				PublicAdditionalLibraries.Add(Path.Combine(LibCurlPath, "lib", PlatformSubdir, "Release", OpenSSLSubdir, "libcurl.lib"));
			}
		}

		// Our build requires nghttp2, OpenSSL and zlib, so ensure they're linked in
		AddEngineThirdPartyPrivateStaticDependencies(Target, new string[]
		{
			"nghttp2",
			"OpenSSL",
			"zlib"
		});
	}
}
