// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;
using System;

public class WebRTC : ModuleRules
{
	protected string ConfigPath {get; private set; }

	protected virtual bool bShouldUseWebRTC
	{
		get =>
			Target.Platform.IsInGroup(UnrealPlatformGroup.Windows) ||
			(Target.IsInPlatformGroup(UnrealPlatformGroup.Unix) && Target.Architecture == UnrealArch.X64) ||
			Target.Platform == UnrealTargetPlatform.Mac ||
			Target.Platform == UnrealTargetPlatform.IOS ||
			Target.Platform.IsInGroup(UnrealPlatformGroup.Android);
	}

	//Config switch to use new WebRTC version 5414 (M109)
	protected virtual bool bShouldUse5414WebRTC
	{
		get =>
			true;
	}

	// The WebRTC build Target links. Each is a separate build with its own headers
	// and libraries. There is one per OpenSSL version, since WebRTC is compiled
	// against OpenSSL's headers; empty is the original layout.
	private static string SelectedBuild(ReadOnlyTargetRules Target)
	{
		// Android only has the original build, whatever OpenSSL the target links.
		// It was compiled against OpenSSL 1.1.1t, and the arm64 libwebrtc.a has
		// those OpenSSL objects archived inside it, so it has to be rebuilt before
		// it is linked into a target that is on another OpenSSL version.
		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Android))
		{
			return string.Empty;
		}

		return OpenSSL.GetDependentLibrarySubdirectory(Target);
	}

	// WebRTC 5414 does not contain libvpx: it links the LibVpx module, and libvpx
	// refuses to create an encoder built for another release's ABI, which leaves
	// WebRTC without VP8 and VP9 encoding. So LibVpx has to provide the release
	// the selected build was compiled against. Each build is listed here with
	// that release; update its entry whenever the build is replaced.
	public static System.Version LibVpxVersionBuiltAgainst(ReadOnlyTargetRules Target)
	{
		switch (SelectedBuild(Target))
		{
			case "OpenSSL-3.5.9": return new System.Version(1, 15, 1);
			default:              return new System.Version(1, 14, 1);
		}
	}

	public WebRTC(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		// WebRTC binaries with debug symbols are huge hence the Release binaries do not have any
		// if you want to have debug symbols with shipping you will need to build with debug instead  
		if (Target.Configuration != UnrealTargetConfiguration.Debug)
		{
			ConfigPath = "Release";
		}
		else
		{
			// The debug webrtc binares are not portable, so we only ship with the release binaries
			// If you wanted, you would need to compile the webrtc binaries in debug and place the Lib and Include folder in the relevant location
			// ConfigPath = "Debug";
			ConfigPath = "Release";
		}

		if (bShouldUseWebRTC)
		{
			string WebRtcSdkPath;
			if (bShouldUse5414WebRTC)
			{
				WebRtcSdkPath = Target.UEThirdPartySourceDirectory + Path.Join("WebRTC", "5414");
				PublicDefinitions.Add("WEBRTC_5414=1");
			}
			else
			{
				WebRtcSdkPath = Target.UEThirdPartySourceDirectory + Path.Join("WebRTC", "4664");
				PublicDefinitions.Add("WEBRTC_5414=0");
			}

			string VS2013Friendly_WebRtcSdkPath = Target.UEThirdPartySourceDirectory;

			string PlatformSubdir = Target.Platform.ToString();

			// A WebRTC build and the headers it was built from have to stay together,
			// so the per-OpenSSL-version split covers both. The suffix is empty for
			// everything still on 1.1.1t, leaving those targets on the original layout.
			string OpenSSLVariant = SelectedBuild(Target);
			string IncludeSubdir = string.IsNullOrEmpty(OpenSSLVariant) ? "Include" : "Include-" + OpenSSLVariant;

			string IncludePath = Path.Combine(WebRtcSdkPath, IncludeSubdir);
			PublicSystemIncludePaths.Add(IncludePath);

			// Include our compatiblity headers
			string CompatIncludesPath = Path.Combine(Target.UEThirdPartySourceDirectory, "WebRTC", "CompatInclude");
			PublicSystemIncludePaths.Add(CompatIncludesPath);

			string AbslthirdPartyIncludePath = Path.Combine(IncludePath, "third_party", "abseil-cpp");
			PublicSystemIncludePaths.Add(AbslthirdPartyIncludePath);

			// libyuv is linked inside WebRTC so just use those headers and binaries where avaliable
			string libyuvthirdPartyIncludePath = Path.Combine(IncludePath, "third_party", "libyuv", "include");
			PublicSystemIncludePaths.Add(libyuvthirdPartyIncludePath);

			if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
			{
				PublicDefinitions.Add("WEBRTC_WIN=1");

				PlatformSubdir = Target.Architecture == UnrealArch.Arm64 ? "WinArm64" : "Win64"; // windows-based platform extensions can share this library
				string LibraryPath = Path.Combine(WebRtcSdkPath, "Lib", PlatformSubdir, ConfigPath, OpenSSLVariant);

				PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, "webrtc.lib"));

				// Additional System library
				PublicSystemLibraries.Add("Secur32.lib");

				// The version of webrtc we depend on, depends on an openssl that depends on zlib
				AddEngineThirdPartyPrivateStaticDependencies(Target, "zlib");


			}
			else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
			{
				PublicDefinitions.Add("WEBRTC_LINUX=1");
				PublicDefinitions.Add("WEBRTC_POSIX=1");

				// This is slightly different than the other platforms
				string LibraryPath = Path.Combine(WebRtcSdkPath, "Lib", PlatformSubdir, Target.Architecture.LinuxName, ConfigPath, OpenSSLVariant);
				PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, "libwebrtc.a"));
			}
			else if (Target.Platform == UnrealTargetPlatform.Mac && bShouldUse5414WebRTC)
			{
				// NOTE: We can't use Target.Platform.IsInGroup(UnrealPlatformGroup.Apple) because that includes tvOS
				PublicDefinitions.Add("WEBRTC_MAC=1");
				PublicDefinitions.Add("WEBRTC_POSIX=1");

				string LibraryPath = Path.Combine(WebRtcSdkPath, "Lib", PlatformSubdir, ConfigPath);
				PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, "libwebrtc.a"));
			}
			else if (Target.Platform == UnrealTargetPlatform.IOS && bShouldUse5414WebRTC)
			{
				// NOTE: We can't use Target.Platform.IsInGroup(UnrealPlatformGroup.Apple) because that includes tvOS
				PublicDefinitions.Add("WEBRTC_MAC=1");
				PublicDefinitions.Add("WEBRTC_POSIX=1");
				PublicDefinitions.Add("WEBRTC_IOS=1");

				string LibraryPath = Path.Combine(WebRtcSdkPath, "Lib", PlatformSubdir, ConfigPath);
				PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, "libwebrtc.a"));
			}
			else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Android) && bShouldUse5414WebRTC)
			{
				// The arm64 libwebrtc.a carries its own copy of OpenSSL 1.1.1t, so it
				// links next to OpenSSL 3 without an error and leaves two OpenSSL
				// versions in one binary. Stop the build here instead. Builds that do
				// not link are let through: installed engine builds and static analysis
				// compile this module's dependents without linking anything.
				if (OpenSSL.TargetUsesOpenSSL3(Target) && !Target.bDisableLinking)
				{
					throw new BuildException("WebRTC for Android was built against OpenSSL 1.1.1t and cannot be linked into a target that uses OpenSSL 3. Rebuild WebRTC for Android against OpenSSL 3, or disable the plugins that depend on it (such as PixelCapture and PixelStreaming2) for Android.");
				}

				PublicDefinitions.Add("WEBRTC_POSIX=1");
				PublicDefinitions.Add("WEBRTC_ANDROID=1");

				string[] Architectures = [
					"arm64-v8a",
					"x86_64"
				];

				foreach (string Architecture in Architectures)
				{				
					string LibraryDirectory = Path.Combine(WebRtcSdkPath, "Lib", PlatformSubdir, Architecture, ConfigPath);
					PublicAdditionalLibraries.Add(Path.Combine(LibraryDirectory, "libwebrtc.a"));
				}

				string PluginPath = Utils.MakePathRelativeTo(ModuleDirectory, Target.RelativeEnginePath);
				AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(PluginPath, "WebRTC_UPL.xml"));
			}

			AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
			AddEngineThirdPartyPrivateStaticDependencies(Target, "libOpus");

			// We remove LibVPX symbols from 5414 and instead depend on the ones provided
			// in engine third party
			if(bShouldUse5414WebRTC)
			{
				AddEngineThirdPartyPrivateStaticDependencies(Target, "LibVpx");
			}
		}

		PublicDefinitions.Add("ABSL_ALLOCATOR_NOTHROW=1");
	}
}
