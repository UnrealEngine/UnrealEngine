// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class OpenSSL : ModuleRules
{
	// OpenSSL 1.1.1 reached end-of-life in September 2023; 3.5 is the current LTS
	// series and is supported until April 2030.
	//
	// Platforms are migrated one at a time: a platform only moves to 3.x once its
	// libraries have been built and checked in under <platform dir>/<version>/.
	// Everything not covered by TargetUsesOpenSSL3() stays on 1.1.1t.
	public const string OpenSSL3VersionString = "3.5.9";
	public const string OpenSSL1VersionString = "1.1.1t";

	/// <summary>
	/// Whether this target links OpenSSL 3.x instead of 1.1.1t.
	///
	/// To roll a single platform back, remove it from here; to roll the whole
	/// engine back to 1.1.1t, return false. A platform can only be added once
	/// 3.x libraries for it have been built and checked in. Platforms that share a
	/// library directory move together, as the Windows group does with Win64's;
	/// otherwise having 3.x on one says nothing about another.
	///
	/// Deliberately static and not virtual, and the version strings above are
	/// constants for the same reason. libcurl, libWebSockets and libstrophe are
	/// compiled against OpenSSL's headers and pick their library folder from
	/// GetDependentLibrarySubdirectory() below, which resolves this. They have no
	/// way to reach an override on a platform subclass of this module, so a
	/// subclass that answered differently would leave this module on one version
	/// and its dependents on another. That is not a build error - it is a silent
	/// ABI mismatch. Keeping one non-overridable answer is what makes the claim
	/// of a single source of truth actually hold.
	/// </summary>
	public static bool TargetUsesOpenSSL3(ReadOnlyTargetRules Target)
	{
		// The Windows group rather than Win64 alone: the other members of the
		// group share the Win64 library folders. Linux is on 3.x for both
		// architectures.
		return Target.Platform.IsInGroup(UnrealPlatformGroup.Windows)
			|| Target.Platform == UnrealTargetPlatform.Linux
			|| Target.Platform == UnrealTargetPlatform.LinuxArm64
			|| Target.Platform == UnrealTargetPlatform.Android;
	}

	/// <summary>
	/// Subfolder that libraries linking OpenSSL statically use to keep a build per
	/// OpenSSL version side by side, so switching version is a change here rather
	/// than a rebuild of every dependent library.
	///
	/// Only 3.x gets a subfolder. The 1.1.1t builds stay exactly where they have
	/// always been, and this returns empty for them. That asymmetry is deliberate:
	/// moving them would mean relocating every Windows library in the depot and
	/// would rely on this function answering "OpenSSL-1.1.1t" for every target
	/// that reads those folders - including the other members of the Windows
	/// platform group, which share the Win64 directories. Miss one and it looks in
	/// a directory the split has emptied and fails to link. Leaving 1.1.1t in
	/// place means nothing that is not explicitly moved to 3.x can be affected,
	/// and reverting is this function returning empty again.
	/// </summary>
	public static string GetDependentLibrarySubdirectory(ReadOnlyTargetRules Target)
	{
		return TargetUsesOpenSSL3(Target) ? "OpenSSL-" + OpenSSL3VersionString : string.Empty;
	}

	public OpenSSL(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		// Lets shared headers such as SslIncludes.h tell whether the module including
		// them links this OpenSSL. WITH_SSL cannot answer that: it describes the SSL
		// module, and some modules link OpenSSL on platforms where SSL does not.
		PublicDefinitions.Add("WITH_OPENSSL_MODULE=1");

		string OpenSSLVersion = TargetUsesOpenSSL3(Target) ? OpenSSL3VersionString : OpenSSL1VersionString;
		string IncOpenSSLPath = Path.Combine(ModuleDirectory, OpenSSLVersion, "include");
		string LibOpenSSLPath = Path.Combine(PlatformModuleDirectory, OpenSSLVersion, "lib");
		string PlatformSubdir = PlatformSubdirectoryName;
		
		string ConfigFolder = (Target.Configuration == UnrealTargetConfiguration.Debug && Target.bDebugBuildsActuallyUseDebugCRT) ? "Debug" : "Release";

		if (TargetUsesOpenSSL3(Target))
		{
			// OpenSSL 3.0 deprecated the low-level APIs (SHA256_Init, RSA_sign and
			// so on) that several engine modules still call. They remain fully
			// functional in 3.x, but every call is a C4996 warning, which breaks
			// builds that treat warnings as errors. This turns OpenSSL's
			// deprecation attributes into no-ops for everything that includes its
			// headers. Remove it once those call sites have moved to the EVP API.
			PublicDefinitions.Add("OPENSSL_SUPPRESS_DEPRECATED");
		}

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Apple))
		{
			// all IOS platforms share include dir
			string IncPlatformName = Target.IsInPlatformGroup(UnrealPlatformGroup.IOS) ? "IOS" : PlatformSubdir;
			PublicSystemIncludePaths.Add(Path.Combine(IncOpenSSLPath, IncPlatformName));

			string LibPath = Path.Combine(LibOpenSSLPath, PlatformSubdir);

			bool bIsSimulator = (Target.Platform != UnrealTargetPlatform.Mac) &&
				(Target.Architecture == UnrealArch.IOSSimulator || Target.Architecture == UnrealArch.TVOSSimulator);
			string LibExt = bIsSimulator ? ".sim.a" : ".a";
			PublicAdditionalLibraries.Add(Path.Combine(LibPath, "libssl" + LibExt));
			PublicAdditionalLibraries.Add(Path.Combine(LibPath, "libcrypto" + LibExt));
		}
		else if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
		{
			if (Target.Architecture == UnrealArch.Arm64)
			{
				PlatformSubdir = "WinArm64";
			}
			else if (TargetUsesOpenSSL3(Target))
			{
				// No "VSxxxx" folder under Win64 for 3.x. The MSVC ABI has been stable
				// since VS2015, so that level only ever held a single build, and every
				// toolchain resolved to the same VS2015 directory anyway.
				PlatformSubdir = "Win64";
			}
			else
			{
				string VSVersion = "VS" + Target.WindowsPlatform.GetVisualStudioCompilerVersionName();
				PlatformSubdir = Path.Combine("Win64", VSVersion);
			}

			// Add includes
			PublicSystemIncludePaths.Add(Path.Combine(IncOpenSSLPath, PlatformSubdir));

			// Add Libs
			string LibPath = Path.Combine(LibOpenSSLPath, PlatformSubdir, ConfigFolder);

			PublicAdditionalLibraries.Add(Path.Combine(LibPath, "libssl.lib"));
			PublicAdditionalLibraries.Add(Path.Combine(LibPath, "libcrypto.lib"));
			PublicSystemLibraries.Add("crypt32.lib");
		}
		else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
		{
			string IncludePath = Path.Combine(IncOpenSSLPath, "Unix");
			string LibraryPath = Path.Combine(LibOpenSSLPath, "Unix", Target.Architecture.LinuxName);

			PublicSystemIncludePaths.Add(IncludePath);
			PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, "libssl.a"));
			PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, "libcrypto.a"));
		}
		else if (Target.Platform == UnrealTargetPlatform.Android)
		{
			string IncludePath = Path.Combine(IncOpenSSLPath, "Android");
			string LibraryPath = Path.Combine(LibOpenSSLPath, "Android");

			// 3.x is only built for the architectures UE still targets; the 1.1.1t
			// folder also holds a 32-bit x86 build.
			string[] Architectures = TargetUsesOpenSSL3(Target)
				? new string[] { "ARM64", "x64" }
				: new string[] { "ARM64", "x86", "x64" };

			PublicSystemIncludePaths.Add(IncludePath);

			foreach(var Architecture in Architectures)
			{
				PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, Architecture, "libcrypto.a"));
				PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, Architecture, "libssl.a"));
			}
		}
	}
}
