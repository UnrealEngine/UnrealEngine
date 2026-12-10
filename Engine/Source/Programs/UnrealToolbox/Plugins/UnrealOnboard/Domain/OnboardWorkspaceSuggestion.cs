// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

sealed record OnboardDrive(string Root, long FreeBytes);

/// <summary>Calculates workspace suggestions from plain machine and workspace values.</summary>
static class OnboardWorkspaceSuggestion
{
	public static OnboardDrive? SelectDrive(IReadOnlyList<OnboardDrive> drives, IEnumerable<P4Workspace> workspaces, string? systemDrive)
	{
		P4Workspace[] existing = workspaces.ToArray();
		return drives.OrderByDescending(candidate => existing.Any(workspace => Path.IsPathFullyQualified(workspace.Root)
				&& WorkspaceValidation.SamePath(candidate.Root, Path.GetPathRoot(workspace.Root))))
			.ThenBy(candidate => WorkspaceValidation.SamePath(candidate.Root, systemDrive))
			.ThenByDescending(candidate => candidate.FreeBytes)
			.ThenBy(candidate => candidate.Root, StringComparer.OrdinalIgnoreCase).FirstOrDefault();
	}

	public static string NamePart(string value)
	{
		string part = new string(value.Select(character => char.IsAsciiLetterOrDigit(character) || character is '_' or '-' or '.' ? character : '-').ToArray())
			.Replace("..", "-", StringComparison.Ordinal).Trim('-', '_', '.');
		return part.Length == 0 ? "Workspace" : part;
	}

	public static string ClientName(string user, string machine, string stream, string suffix)
		=> $"{NamePart(user)}_{NamePart(machine)}_{stream}_{suffix}";
}
