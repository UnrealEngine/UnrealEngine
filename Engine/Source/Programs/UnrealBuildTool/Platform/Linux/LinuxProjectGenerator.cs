// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Base class for platform-specific project generators
	/// </summary>
	class LinuxProjectGenerator : PlatformProjectGenerator
	{
		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="arguments">Command line arguments passed to the project generator</param>
		/// <param name="logger">Logger for output</param>
#pragma warning disable IDE0060 // Remove unused parameter - constructor is found by reflection in GenerateProjectFilesMode.ExecuteAsync
		public LinuxProjectGenerator(CommandLineArguments arguments, ILogger logger)
			: base(logger)
#pragma warning restore IDE0060
		{
		}

		/// <summary>
		/// Enumerate all the platforms that this generator supports
		/// </summary>
		public override IEnumerable<UnrealTargetPlatform> GetPlatforms()
		{
			yield return UnrealTargetPlatform.Linux;
			yield return UnrealTargetPlatform.LinuxArm64;
		}

		/// <inheritdoc/>
		public override bool HasVisualStudioSupport(VSSettings inVSSettings)
		{
			return false;
		}

		/// <inheritdoc/>
		public override IReadOnlyList<string> GetSystemIncludeSearchPaths(UEBuildTarget inTarget)
		{
			List<string> result = [];
			string? useLibcxxEnvVarOverride = Environment.GetEnvironmentVariable("UE_LINUX_USE_LIBCXX");
			bool shouldUseLibcxx = String.IsNullOrEmpty(useLibcxxEnvVarOverride) || useLibcxxEnvVarOverride == "1";

			UnrealArch targetArchitecture = inTarget.Architectures.SingleArchitecture;

			UEBuildPlatformSDK buildPlatformSdk = UEBuildPlatform.GetSDK(inTarget.Platform)!;
			LinuxPlatformSDK? linuxPlatformSdk = buildPlatformSdk as LinuxPlatformSDK;
			string? internalSdkPath = buildPlatformSdk.GetInternalSDKPath();
			string? baseLinuxPath = internalSdkPath ?? linuxPlatformSdk?.GetBaseLinuxPathForArchitecture(targetArchitecture)?.FullName;

			if (shouldUseLibcxx && baseLinuxPath is not null)
			{
				// libc++ include directories
				result.Add(Path.Combine(baseLinuxPath, "include"));
				result.Add(Path.Combine(baseLinuxPath, "include", "c++", "v1"));
			}

			if (internalSdkPath != null)
			{
				string platformSdkVersionString = buildPlatformSdk.GetInstalledVersion()!;
				string version = GetLinuxToolchainVersionFromFullString(platformSdkVersionString);
				string clangIncludeDirectory = Path.Combine(internalSdkPath, "lib/clang/" + version + "/include/");

				result.Add(Path.Combine(internalSdkPath, "include"));
				result.Add(Path.Combine(internalSdkPath, "include/c++/v1"));
				result.Add(Path.Combine(internalSdkPath, "usr/include"));
				result.Add(clangIncludeDirectory);
				if (!Directory.Exists(clangIncludeDirectory))
				{
					Logger.LogWarning("Clang include directory doesn't exist on disk. VersionString={VersionString}, ClangDir={ClangDir}",
						platformSdkVersionString, clangIncludeDirectory);
				}
			}

			return [.. result.Distinct()];
		}

		/// <summary>
		/// Get clang toolchain version from full version string
		/// v17_clang-10.0.1-centos7 -> 10.0.1
		/// v17_clang-16.0.1-centos7 -> 16
		/// </summary>
		/// <param name="fullVersion">Full clang toolchain version string. Example: "v17_clang-10.0.1-centos7"</param>
		/// <returns>Clang toolchain version. Example: 10.0.1 or 16</returns>
		/// <remarks>Starting with clang 16.x the directory naming changed to include major version only</remarks>
		private static string GetLinuxToolchainVersionFromFullString(string fullVersion)
		{
			string fullVersionPattern = @"^v[0-9]+_.*-(([0-9]+)\.[0-9]+\.[0-9]+)-.*$";
			Regex regex = new(fullVersionPattern);
			Match match = regex.Match(fullVersion);
			if (!match.Success)
			{
				throw new ArgumentException("Wrong full version string", fullVersion);
			}

			Group majorVersionGroup = match.Groups[2];
			CaptureCollection majorVersionCaptures = majorVersionGroup.Captures;
			if (majorVersionCaptures.Count != 1)
			{
				throw new ArgumentException("Multiple regex captures in major version string", fullVersion);
			}

			if (Int32.TryParse(majorVersionCaptures[0].Value, out int majorVersion))
			{
				if (majorVersion >= 16)
				{
					return majorVersionCaptures[0].Value;
				}
			}

			Group fullNumberVersionGroup = match.Groups[1];
			CaptureCollection fullNumberVersionCaptures = fullNumberVersionGroup.Captures;
			return fullNumberVersionCaptures[0].Value;
		}
	}
}
