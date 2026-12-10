// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealToolbox
{
	static class ProjectContextPath
	{
		public static StringComparer Comparer { get; } = GetComparer(OperatingSystem.IsLinux());
		public static StringComparison Comparison { get; } = GetComparison(OperatingSystem.IsLinux());

		internal static StringComparer GetComparer(bool isLinux)
		{
			return isLinux ? StringComparer.Ordinal : StringComparer.OrdinalIgnoreCase;
		}

		internal static StringComparison GetComparison(bool isLinux)
		{
			return isLinux ? StringComparison.Ordinal : StringComparison.OrdinalIgnoreCase;
		}

		internal static string NormalizeProjectPath(string projectPath)
		{
			return projectPath.Replace(Path.AltDirectorySeparatorChar, Path.DirectorySeparatorChar);
		}

		public static bool TryGetRelativePath(string rootDirectory, string candidatePath, out string relativePath)
		{
			return TryGetRelativePath(rootDirectory, candidatePath, Comparison, out relativePath);
		}

		internal static bool TryGetRelativePath(
			string rootDirectory,
			string candidatePath,
			StringComparison comparison,
			out string relativePath)
		{
			string normalizedRoot = Path.TrimEndingDirectorySeparator(Path.GetFullPath(rootDirectory));
			string normalizedCandidate = Path.GetFullPath(candidatePath);
			if (String.Equals(normalizedRoot, normalizedCandidate, comparison))
			{
				relativePath = ".";
				return true;
			}

			string rootPrefix = Path.EndsInDirectorySeparator(normalizedRoot)
				? normalizedRoot
				: $"{normalizedRoot}{Path.DirectorySeparatorChar}";
			if (!normalizedCandidate.StartsWith(rootPrefix, comparison))
			{
				relativePath = String.Empty;
				return false;
			}

			relativePath = normalizedCandidate.Substring(rootPrefix.Length);
			return true;
		}

		public static string NormalizeExistingFile(string path)
		{
			string fullPath = Path.GetFullPath(path);
			return OperatingSystem.IsWindows() && File.Exists(fullPath)
				? FileReference.FindCorrectCase(new FileReference(fullPath)).FullName
				: fullPath;
		}

		public static string NormalizeExistingDirectory(string path)
		{
			string fullPath = Path.GetFullPath(path);
			return OperatingSystem.IsWindows() && Directory.Exists(fullPath)
				? DirectoryReference.FindCorrectCase(new DirectoryReference(fullPath)).FullName
				: fullPath;
		}
	}
}
