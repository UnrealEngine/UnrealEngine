// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using EpicGames.Core;
using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	sealed record ExternalToolProfileIdentity(ToolId ToolId, ToolSourceInfo Source, string Revision, string SnapshotKey);

	/// <summary>Application context for launch and profiles, independent of deployment ownership.</summary>
	sealed record ToolLaunchContext(ToolId ToolId, ToolLaunchProfileId Identity, DirectoryReference ApplicationDirectory, ToolConfig Config, string? ExternalExecutablePath = null, string? ApplicationUserModelId = null)
	{
		public string? CodexNpmPackageRoot { get; init; }
		public IReadOnlyList<string> RuntimeExecutablePaths { get; init; } = Array.Empty<string>();
		public IReadOnlyDictionary<string, string> RuntimeScriptPaths { get; init; } = new Dictionary<string, string>();

		public static ToolLaunchContext FromDeployment(ToolId toolId, CurrentToolDeploymentInfo current)
			=> new ToolLaunchContext(toolId, new ToolLaunchProfileId { DeploymentId = current.Id }, current.Dir!, current.Config);

		public bool MatchesApplication(ToolLaunchContext other, bool compareRuntimePaths = true)
			=> ToolId == other.ToolId && Identity.DeploymentId == other.Identity.DeploymentId
				&& Identity.ExternalIdentity?.Source == other.Identity.ExternalIdentity?.Source
				&& ApplicationUserModelId == other.ApplicationUserModelId
				&& (!compareRuntimePaths || RuntimeExecutablePaths.Count == other.RuntimeExecutablePaths.Count
					&& RuntimeExecutablePaths.Zip(other.RuntimeExecutablePaths).All(paths => MatchesRuntimePath(paths.First, paths.Second))
					&& RuntimeScriptPaths.Count == other.RuntimeScriptPaths.Count
					&& RuntimeScriptPaths.All(entry => other.RuntimeScriptPaths.Any(otherEntry => MatchesRuntimePath(entry.Key, otherEntry.Key) && MatchesRuntimePath(entry.Value, otherEntry.Value)))
					&& other.RuntimeScriptPaths.All(entry => RuntimeScriptPaths.Any(otherEntry => MatchesRuntimePath(entry.Key, otherEntry.Key) && MatchesRuntimePath(entry.Value, otherEntry.Value))))
				&& String.Equals(CodexNpmPackageRoot, other.CodexNpmPackageRoot, StringComparison.OrdinalIgnoreCase)
				&& String.Equals(ApplicationDirectory.FullName, other.ApplicationDirectory.FullName, StringComparison.OrdinalIgnoreCase)
				&& String.Equals(ExternalExecutablePath, other.ExternalExecutablePath, StringComparison.OrdinalIgnoreCase);

		static bool MatchesRuntimePath(string first, string second)
		{
			if (ToolProcessSnapshot.PathComparer.Equals(first, second))
			{
				return true;
			}
			try
			{
				if (ToolProcessSnapshot.PathComparer.Equals(ToolProcessSnapshot.ResolveExecutablePath(first), ToolProcessSnapshot.ResolveExecutablePath(second)))
				{
					return true;
				}
				if (!OperatingSystem.IsWindows() && !OperatingSystem.IsMacOS())
				{
					return false;
				}
				using FileStream firstFile = new FileStream(first, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
				using FileStream secondFile = new FileStream(second, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
				return ToolProcessSnapshot.ReadFileIdentity(firstFile.SafeFileHandle) == ToolProcessSnapshot.ReadFileIdentity(secondFile.SafeFileHandle);
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or Win32Exception or ArgumentException or NotSupportedException)
			{
				return false;
			}
		}
	}
}
