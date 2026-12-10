// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Reads the build version file EpicClang deploys in its version directory.
	/// It records the forked Clang's semantic version and a build id that changes whenever the fork changes, even when the semantic version does not.
	/// UnrealBuildTool folds the build id into its local and Unreal Build Accelerator cache keys, so a new EpicClang with the same Clang version still invalidates stale artifacts.
	/// </summary>
	static class EpicClangVersion
	{
		/// <summary>
		/// Name of the build version file.
		/// </summary>
		public const string BuildVersionFileName = "Build.version";

		/// <summary>
		/// Reads the build id from the build version file in the given directory.
		/// Returns null when the file is absent (an older or non-EpicClang toolchain).
		/// Throws when it is malformed or its version disagrees with the version UBT independently detected.
		/// </summary>
		/// <param name="versionDir">The EpicClang version directory that should contain the build version file.</param>
		/// <param name="detectedVersion">The compiler version UBT parsed independently (PE metadata on Windows, "clang --version" on Linux).</param>
		/// <param name="compilerDescription">Human readable compiler name, used in diagnostics.</param>
		/// <param name="logger">Logger for diagnostics.</param>
		/// <returns>The build id, or null if the file was not found.</returns>
		public static string? TryReadBuildId(DirectoryReference versionDir, string detectedVersion, string compilerDescription, ILogger logger)
		{
			FileReference versionFile = FileReference.Combine(versionDir, BuildVersionFileName);
			if (!FileReference.Exists(versionFile))
			{
				return null;
			}

			string? version = null;
			string? buildId = null;
			foreach (string rawLine in FileReference.ReadAllText(versionFile).Split('\n'))
			{
				string line = rawLine.Trim();
				int separator = line.IndexOf('=', StringComparison.Ordinal);
				if (separator < 0)
				{
					continue;
				}

				string key = line.Substring(0, separator).Trim();
				string value = line.Substring(separator + 1).Trim();
				if (key.Equals("Version", StringComparison.OrdinalIgnoreCase))
				{
					version = value;
				}
				else if (key.Equals("BuildId", StringComparison.OrdinalIgnoreCase))
				{
					buildId = value;
				}
			}

			if (String.IsNullOrEmpty(version) || String.IsNullOrEmpty(buildId))
			{
				throw new BuildException("EpicClang build version file {0} is malformed; expected 'Version=' and 'BuildId=' entries.", versionFile);
			}

			if (!VersionsMatch(version, detectedVersion))
			{
				throw new BuildException(
					"EpicClang build version file {0} reports version {1}, but the {2} compiler in {3} was detected as version {4}. The recorded semantic version must match the Clang version the compiler reports; this toolchain deployment is inconsistent.",
					versionFile, version, compilerDescription, versionDir, detectedVersion);
			}

			logger.LogDebug("Found EpicClang build id {BuildId} (version {Version}) for {Compiler} in {VersionDir}", buildId, version, compilerDescription, versionDir);
			return buildId;
		}

		/// <summary>
		/// Compares two version strings on their leading numeric major.minor.patch components, so "20.1.8", "20.1.8.0" and "20.1.8-epic" all match. This tolerates the differing trailing detail the PE-metadata and "clang --version" paths can produce while still catching a genuine mismatch.
		/// </summary>
		static bool VersionsMatch(string a, string b)
		{
			return NormalizeVersion(a) == NormalizeVersion(b);
		}

		static string NormalizeVersion(string version)
		{
			List<string> components = [];
			foreach (string part in version.Split('.'))
			{
				// Take each component's leading digits, so a suffixed patch like "8-epic" still contributes "8".
				string digits = new([.. part.TakeWhile(Char.IsAsciiDigit)]);
				if (digits.Length == 0)
				{
					break;
				}
				components.Add(digits);
				if (components.Count == 3)
				{
					break;
				}
			}
			return String.Join('.', components);
		}
	}
}
