// Copyright Epic Games, Inc. All Rights Reserved.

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
		/// <param name="VersionDir">The EpicClang version directory that should contain the build version file.</param>
		/// <param name="DetectedVersion">The compiler version UBT parsed independently (PE metadata on Windows, "clang --version" on Linux).</param>
		/// <param name="CompilerDescription">Human readable compiler name, used in diagnostics.</param>
		/// <param name="Logger">Logger for diagnostics.</param>
		/// <returns>The build id, or null if the file was not found.</returns>
		public static string? TryReadBuildId(DirectoryReference VersionDir, string DetectedVersion, string CompilerDescription, ILogger Logger)
		{
			FileReference VersionFile = FileReference.Combine(VersionDir, BuildVersionFileName);
			if (!FileReference.Exists(VersionFile))
			{
				return null;
			}

			string? Version = null;
			string? BuildId = null;
			foreach (string RawLine in FileReference.ReadAllText(VersionFile).Split('\n'))
			{
				string Line = RawLine.Trim();
				int Separator = Line.IndexOf('=', StringComparison.Ordinal);
				if (Separator < 0)
				{
					continue;
				}

				string Key = Line.Substring(0, Separator).Trim();
				string Value = Line.Substring(Separator + 1).Trim();
				if (Key.Equals("Version", StringComparison.OrdinalIgnoreCase))
				{
					Version = Value;
				}
				else if (Key.Equals("BuildId", StringComparison.OrdinalIgnoreCase))
				{
					BuildId = Value;
				}
			}

			if (String.IsNullOrEmpty(Version) || String.IsNullOrEmpty(BuildId))
			{
				throw new BuildException("EpicClang build version file {0} is malformed; expected 'Version=' and 'BuildId=' entries.", VersionFile);
			}

			if (!VersionsMatch(Version, DetectedVersion))
			{
				throw new BuildException(
					"EpicClang build version file {0} reports version {1}, but the {2} compiler in {3} was detected as version {4}. The recorded semantic version must match the Clang version the compiler reports; this toolchain deployment is inconsistent.",
					VersionFile, Version, CompilerDescription, VersionDir, DetectedVersion);
			}

			Logger.LogDebug("Found EpicClang build id {BuildId} (version {Version}) for {Compiler} in {VersionDir}", BuildId, Version, CompilerDescription, VersionDir);
			return BuildId;
		}

		/// <summary>
		/// Compares two version strings on their leading numeric major.minor.patch components, so "20.1.8", "20.1.8.0" and "20.1.8-epic" all match. This tolerates the differing trailing detail the PE-metadata and "clang --version" paths can produce while still catching a genuine mismatch.
		/// </summary>
		static bool VersionsMatch(string A, string B)
		{
			return NormalizeVersion(A) == NormalizeVersion(B);
		}

		static string NormalizeVersion(string Version)
		{
			List<string> Components = new();
			foreach (string Part in Version.Split('.'))
			{
				// Take each component's leading digits, so a suffixed patch like "8-epic" still contributes "8".
				string Digits = new string(Part.TakeWhile(Char.IsAsciiDigit).ToArray());
				if (Digits.Length == 0)
				{
					break;
				}
				Components.Add(Digits);
				if (Components.Count == 3)
				{
					break;
				}
			}
			return String.Join('.', Components);
		}
	}
}
