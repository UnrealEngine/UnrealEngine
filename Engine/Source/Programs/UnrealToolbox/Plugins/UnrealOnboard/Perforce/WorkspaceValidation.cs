// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

static class WorkspaceValidation
{
	public static string? Validate(string? client, string? root)
	{
		if (string.IsNullOrWhiteSpace(client))
		{
			return "Enter a workspace name.";
		}
		if (!client.Any(char.IsAsciiLetterOrDigit) || client.Any(c => !char.IsAsciiLetterOrDigit(c) && c != '_' && c != '-' && c != '.')
			|| client.Contains("..", StringComparison.Ordinal) || client.StartsWith('-'))
		{
			return "Use letters, numbers, underscores, hyphens or periods, including at least one letter or number. Do not start with a hyphen or use consecutive periods.";
		}
		if (string.IsNullOrWhiteSpace(root))
		{
			return "Enter a workspace root folder.";
		}
		try
		{
			if (!Path.IsPathFullyQualified(root) || root.IndexOfAny(Path.GetInvalidPathChars()) >= 0)
			{
				return "Enter a full, valid workspace folder path.";
			}
			string fullPath = Path.GetFullPath(root);
			if (OperatingSystem.IsWindows() && (fullPath.StartsWith(@"\\?\", StringComparison.Ordinal) || fullPath.StartsWith(@"\\.\", StringComparison.Ordinal)))
			{
				return "Choose a standard folder path without a Windows device prefix.";
			}
			string pathRoot = Path.GetPathRoot(fullPath)!;
			if (SamePath(fullPath, pathRoot))
			{
				return "Choose a workspace folder, not a drive or share root.";
			}
			if (OperatingSystem.IsWindows() && fullPath[pathRoot.Length..].Split(Path.DirectorySeparatorChar).Any(segment =>
				segment.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || segment.EndsWith('.') || segment.EndsWith(' ') || IsWindowsDeviceName(segment)))
			{
				return "Enter a full, valid workspace folder path.";
			}
		}
		catch (Exception ex) when (ex is ArgumentException or NotSupportedException or PathTooLongException)
		{
			return "Enter a full, valid workspace folder path.";
		}
		return null;
	}

	static bool IsWindowsDeviceName(string segment)
	{
		ReadOnlySpan<char> name = segment.AsSpan();
		int extension = name.IndexOf('.');
		if (extension >= 0)
		{
			name = name[..extension];
		}
		name = name.TrimEnd(' ');
		if (segment.Equals("CONIN$", StringComparison.OrdinalIgnoreCase)
			|| segment.Equals("CONOUT$", StringComparison.OrdinalIgnoreCase)
			|| name.Equals("CON", StringComparison.OrdinalIgnoreCase)
			|| name.Equals("PRN", StringComparison.OrdinalIgnoreCase)
			|| name.Equals("AUX", StringComparison.OrdinalIgnoreCase)
			|| name.Equals("NUL", StringComparison.OrdinalIgnoreCase))
		{
			return true;
		}
		return name.Length == 4
			&& (name[3] is >= '1' and <= '9' or '\u00b9' or '\u00b2' or '\u00b3')
			&& (name[..3].Equals("COM", StringComparison.OrdinalIgnoreCase)
				|| name[..3].Equals("LPT", StringComparison.OrdinalIgnoreCase));
	}

	public static string? ValidateExisting(string client, string root, IReadOnlyList<P4Workspace> workspaces, StringComparison clientComparison = StringComparison.OrdinalIgnoreCase)
	{
		foreach (P4Workspace workspace in workspaces)
		{
			if (string.Equals(workspace.Name, client, clientComparison))
			{
				if (!SamePath(root, workspace.Root))
				{
					return "This workspace already has a different root. Use its existing root or choose a new workspace name.";
				}
				continue;
			}
			if (ContainsPath(root, workspace.Root) || ContainsPath(workspace.Root, root))
			{
				return $"The folder overlaps workspace '{workspace.Name}'. Choose a folder outside existing workspaces, or select that workspace to reuse it.";
			}
		}
		return null;
	}

	public static bool SamePath(string? first, string? second)
		=> Normalize(first) is string path && string.Equals(path, Normalize(second), PathComparison);

	static bool ContainsPath(string parent, string child)
		=> Normalize(parent) is string parentPath && Normalize(child) is string childPath
			&& (string.Equals(parentPath, childPath, OverlapComparison)
				|| childPath.StartsWith((Path.EndsInDirectorySeparator(parentPath) ? parentPath : parentPath + Path.DirectorySeparatorChar), OverlapComparison));

	// Conservatively detect overlaps on macOS without permitting root moves on case-sensitive volumes.
	static StringComparison OverlapComparison => OperatingSystem.IsMacOS() ? StringComparison.OrdinalIgnoreCase : PathComparison;

	static StringComparison PathComparison => OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;

	static string? Normalize(string? path)
	{
		try
		{
			return string.IsNullOrWhiteSpace(path) || !Path.IsPathFullyQualified(path) ? null
				: Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));
		}
		catch (Exception ex) when (ex is ArgumentException or NotSupportedException or PathTooLongException)
		{
			return null;
		}
	}
}
