// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

#nullable enable

namespace AutomationTool;

/// <summary>
/// Finds the files that changes modified (deletes included, as in p4 files), as paths relative to the workspace root, such as "Engine/Source/Runtime/Core/Private/Foo.cpp".
/// Used by the FindModifiedFiles BuildGraph task, and callable directly from C# graphs.
/// </summary>
public static class ModifiedFiles
{
	/// <summary>
	/// The files the changes of a range modified that match any of the path specs, in this workspace (Perforce or Lore), sorted.
	/// </summary>
	/// <param name="pathSpecs">Perforce path specs relative to the workspace root, such as "Engine/Source/...": "..." matches any depth, "*" one path segment.</param>
	/// <param name="range">The changes to find the files of. A Lore-only range throws in a Perforce workspace.</param>
	/// <param name="outputFile">The file to write the list to, one path a line, or null.</param>
	/// <param name="logger">Logs the files found for each path spec.</param>
	/// <param name="cancellationToken">Cancels the Perforce queries.</param>
	/// <returns>The workspace-relative paths of the files, with forward slashes.</returns>
	public static async Task<IReadOnlyList<string>> FindAsync(IReadOnlyList<string> pathSpecs, ModifiedFilesRange range, FileReference? outputFile, ILogger logger, CancellationToken cancellationToken = default)
	{
		SortedSet<string> allLocalFiles = CommandUtils.LoreEnabled
			? FindLore(pathSpecs, range, logger)
			: await FindPerforceAsync(pathSpecs, range, logger, cancellationToken);

		logger.LogInformation("Found {NumFiles} total modified files", allLocalFiles.Count);
		if (outputFile != null)
		{
			await FileReference.WriteAllLinesAsync(outputFile, allLocalFiles, cancellationToken);
			logger.LogInformation("Written {OutputFile}", outputFile);
		}
		return [.. allLocalFiles];
	}

	/// <summary>Perforce: the files matching each path spec in the client at the range, mapped to the workspace through the stream view.</summary>
	/// <param name="pathSpecs">The path specs, relative to the workspace root.</param>
	/// <param name="range">The changes; not a Lore-only range.</param>
	/// <param name="logger">Logs the files found.</param>
	/// <param name="cancellationToken">Cancels the Perforce queries.</param>
	/// <returns>The workspace-relative paths.</returns>
	private static async Task<SortedSet<string>> FindPerforceAsync(IReadOnlyList<string> pathSpecs, ModifiedFilesRange range, ILogger logger, CancellationToken cancellationToken)
	{
		string revisionRange = GetPerforceRevisionRange(range);

		using IPerforceConnection connection = await PerforceConnection.CreateAsync(CommandUtils.P4Settings, logger);
		StreamRecord streamRecord = await connection.GetStreamAsync(CommandUtils.P4Env.Branch, true, cancellationToken);
		PerforceViewMap viewMap = PerforceViewMap.Parse(streamRecord.View);

		SortedSet<string> allLocalFiles = [];
		foreach (string pathSpec in pathSpecs)
		{
			string filter = $"//{connection.Settings.ClientName}/{pathSpec}{revisionRange}";

			HashSet<string> localFiles = [];
			List<FilesRecord> files = await connection.FilesAsync(FilesOptions.None, filter, cancellationToken);
			foreach (FilesRecord file in files)
			{
				if (viewMap.TryMapFile(file.DepotFile, StringComparison.OrdinalIgnoreCase, out string localFile))
				{
					localFiles.Add(localFile);
				}
				else
				{
					logger.LogInformation("Unable to map {DepotFile} to workspace; skipping.", file.DepotFile);
				}
			}

			LogFiles(filter, localFiles, logger);
			allLocalFiles.UnionWith(localFiles);
		}
		return allLocalFiles;
	}

	/// <summary>Lore: the files the range's revisions changed (a move also lists its source as a delete) that match each path spec.</summary>
	/// <param name="pathSpecs">The path specs, relative to the workspace root.</param>
	/// <param name="range">The changes.</param>
	/// <param name="logger">Logs the files found.</param>
	/// <returns>The workspace-relative paths.</returns>
	private static SortedSet<string> FindLore(IReadOnlyList<string> pathSpecs, ModifiedFilesRange range, ILogger logger)
	{
		List<string> changedFiles = [];
		switch (range)
		{
			case ModifiedFilesRange.AtChange atChange:
				changedFiles.AddRange(GetLoreRevisionFiles(atChange.Change));
				break;
			case ModifiedFilesRange.LorePreflight:
				changedFiles.AddRange(Lore.Features.GetPreflightFiles().Select(ToWorkspacePath));
				break;
			case ModifiedFilesRange.ChangeRange changeRange:
				{
					// Each change up to the synced one with its own delta; MinChange and MaxChange are change numbers, like CurrentChangelist
					int maxChange = GetLoreMaxChange(changeRange.MaxChange, CommandUtils.CurrentChangelist);
					if (maxChange >= changeRange.MinChange)
					{
						foreach (ChangeInfo info in CommandUtils.SourceControl.GetChanges(CommandUtils.CurrentDepotBranch + "/...", FirstChange: changeRange.MinChange, LastChange: maxChange))
						{
							changedFiles.AddRange(GetLoreRevisionFiles(int.Parse(info.Id, CultureInfo.InvariantCulture)));
						}
					}
					break;
				}
			case ModifiedFilesRange.SinceLoreCommit sinceCommit:
				{
					// A commit id, which may be on another branch: revision numbers are per branch, so the range is walked by signature
					int maxChange = GetLoreMaxChange(sinceCommit.MaxChange, CommandUtils.CurrentChangelist);
					changedFiles.AddRange(Lore.Features.GetFilesChangedSince(sinceCommit.BaseRevision, maxChange).Select(ToWorkspacePath));
					break;
				}
			default:
				throw new AutomationException($"Unknown modified files range {range}");
		}

		SortedSet<string> allLocalFiles = [];
		foreach (string pathSpec in pathSpecs)
		{
			HashSet<string> localFiles = FilterByPathSpec(changedFiles, pathSpec);
			LogFiles(pathSpec, localFiles, logger);
			allLocalFiles.UnionWith(localFiles);
		}
		return allLocalFiles;
	}

	/// <summary>The Perforce revision range of a range, appended to a path spec.</summary>
	/// <param name="range">A range that is not Lore-only.</param>
	/// <returns>"@=Change", "@MinChange,MaxChange", or "@&gt;=MinChange".</returns>
	/// <exception cref="AutomationException">The range is Lore-only.</exception>
	internal static string GetPerforceRevisionRange(ModifiedFilesRange range) => range switch
	{
		ModifiedFilesRange.AtChange atChange => $"@={atChange.Change}",
		ModifiedFilesRange.ChangeRange { MaxChange: int maxChange } changeRange => $"@{changeRange.MinChange},{maxChange}",
		ModifiedFilesRange.ChangeRange changeRange => $"@>={changeRange.MinChange}",
		_ => throw new AutomationException($"{range} can only be found in a Lore workspace"),
	};

	/// <summary>The last change of a Lore range: MaxChange, but no later than the synced change.</summary>
	/// <param name="maxChange">The range's last change, or null for none.</param>
	/// <param name="syncedChange">The workspace's synced change.</param>
	/// <returns>The change number.</returns>
	internal static int GetLoreMaxChange(int? maxChange, int syncedChange) => (maxChange != null) ? Math.Min(maxChange.Value, syncedChange) : syncedChange;

	/// <summary>The files that match a Perforce path spec relative to the workspace root ("..." matches any depth, "*" within one path segment), ignoring case.</summary>
	/// <param name="files">Workspace-relative paths with forward slashes.</param>
	/// <param name="pathSpec">The path spec, such as "Engine/Source/....cpp".</param>
	/// <returns>The matching paths.</returns>
	internal static HashSet<string> FilterByPathSpec(IEnumerable<string> files, string pathSpec)
	{
		Regex pattern = new Regex("^" + Regex.Escape(pathSpec.Replace('\\', '/').TrimStart('/')).Replace(@"\.\.\.", ".*", StringComparison.Ordinal).Replace(@"\*", "[^/]*", StringComparison.Ordinal) + "$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
		return files.Where(file => pattern.IsMatch(file)).ToHashSet();
	}

	/// <summary>The branch-relative paths a change number's own delta touches in Lore (a move also lists its source as a delete).</summary>
	/// <param name="change">The change number.</param>
	/// <returns>The paths.</returns>
	private static IEnumerable<string> GetLoreRevisionFiles(int change)
	{
		string depotBranch = CommandUtils.CurrentDepotBranch;
		return CommandUtils.SourceControl.GetChange(SourceRevision.AtChange(change)).Files.Select(file => file.Path.Substring(depotBranch.Length + 1));
	}

	/// <summary>A local path as a workspace-relative path with forward slashes.</summary>
	/// <param name="localPath">The absolute local path.</param>
	/// <returns>The relative path.</returns>
	private static string ToWorkspacePath(string localPath) => new FileReference(localPath).MakeRelativeTo(UnrealBuildBase.Unreal.RootDirectory).Replace('\\', '/');

	/// <summary>Logs the files found for one path spec.</summary>
	/// <param name="filter">The path spec or query.</param>
	/// <param name="localFiles">The files found.</param>
	/// <param name="logger">The logger.</param>
	private static void LogFiles(string filter, HashSet<string> localFiles, ILogger logger)
	{
		logger.LogInformation("Found {NumFiles} modified files matching {Filter}", localFiles.Count, filter);
		foreach (string localFile in localFiles)
		{
			logger.LogInformation("  {LocalFile}", localFile);
		}
	}
}
