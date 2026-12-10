// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Queries the working set for files tracked by Git, using 'git status --porcelain'.
/// </summary>
class GitSourceFileWorkingSet : ISourceFileWorkingSet
{
	/// <summary>
	/// Maximum time to wait for the 'git status' query to complete before giving up
	/// </summary>
	static readonly TimeSpan s_gitStatusTimeout = TimeSpan.FromSeconds(15);

	readonly string _gitPath;
	readonly DirectoryReference _rootDir;
	readonly ISourceFileWorkingSet? _inner;
	readonly ILogger _logger;

	/// <summary>
	/// The set of files and directories reported by 'git status', queried on first access.
	/// </summary>
	readonly Lazy<(HashSet<FileReference> Files, List<DirectoryReference> Directories)> _workingSet;

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="gitPath">Path to the Git executable</param>
	/// <param name="rootDir">Root directory to run queries from (typically the directory containing the .git folder, to ensure all subfolders can be searched)</param>
	/// <param name="inner">An inner working set. This allows supporting multiple Git repositories (one containing the engine, another containing the project, for example)</param>
	/// <param name="logger">Logger for output</param>
	public GitSourceFileWorkingSet(string gitPath, DirectoryReference rootDir, ISourceFileWorkingSet? inner, ILogger logger)
	{
		_gitPath = gitPath;
		_rootDir = rootDir;
		_inner = inner;
		_logger = logger;
		_workingSet = new(QueryWorkingSet);

		logger.LogInformation("Using 'git status' to determine working set for adaptive non-unity build ({RootDir}).", rootDir);
	}

	/// <inheritdoc/>
	public void Dispose() => _inner?.Dispose();

	/// <inheritdoc/>
	public bool Contains(FileItem file)
	{
		// Generated .cpp files should never be treated as part of the working set
		if (!file.Exists || file.HasExtension(".gen.cpp"))
		{
			return false;
		}

		(HashSet<FileReference> files, List<DirectoryReference> directories) = _workingSet.Value;
		return files.Contains(file.Location)
			|| directories.Any(file.Location.IsUnderDirectory)
			|| (_inner?.Contains(file) ?? false);
	}

	/// <summary>
	/// Run 'git status' and collect the files and directories in the working set.
	/// </summary>
	/// <returns>The files and directories reported by Git, or empty collections if the query fails.</returns>
	(HashSet<FileReference>, List<DirectoryReference>) QueryWorkingSet() => GitStatusAsync().GetAwaiter().GetResult();

	/// <summary>
	/// Run 'git status --porcelain' and parse its output into the working set.
	/// </summary>
	/// <returns>The files and directories reported by Git, or empty collections if the query fails.</returns>
	async Task<(HashSet<FileReference>, List<DirectoryReference>)> GitStatusAsync()
	{
		try
		{
			HashSet<FileReference> files = [];
			List<DirectoryReference> directories = [];

			using TelemetrySpan _ = UbtTracer.StartActiveSpan("GitStatus");
			using CancellationTokenSource cts = new(s_gitStatusTimeout);
			using ManagedProcessGroup group = new();
			using ManagedProcess process = new(group, _gitPath, "--no-optional-locks status --porcelain", _rootDir.FullName, null, ProcessPriorityClass.Normal);
			for (string? line; (line = await process.ReadLineAsync(cts.Token)) != null; )
			{
				AddStatusLine(line, files, directories);
			}
			await process.WaitForExitAsync(cts.Token);
			return (files, directories);
		}
		catch (Exception ex)
		{
			_logger.LogWarning(ex, "Unable to determine git working set: {Message}", ex.Message);
			return ([], []);
		}
	}

	/// <summary>
	/// Parse a line of 'git status --porcelain' output and add any referenced paths to the working set.
	/// </summary>
	void AddStatusLine(ReadOnlySpan<char> line, HashSet<FileReference> files, List<DirectoryReference> directories)
	{
		// Porcelain v1 lines are "XY <path>"; the path starts after the two status columns and separating space.
		if (line.Length <= 3 || line[2] != ' ')
		{
			return;
		}

		ReadOnlySpan<char> entry = line[3..].Trim();

		// Rename/copy entries are "<old> -> <new>"; record both sides.
		int arrowIdx = entry.IndexOf(" -> ", StringComparison.Ordinal);
		if (arrowIdx == -1)
		{
			AddPath(entry, files, directories);
		}
		else
		{
			AddPath(entry[..arrowIdx], files, directories);
			AddPath(entry[(arrowIdx + 4)..], files, directories);
		}
	}

	/// <summary>
	/// Add a path from the status output to the working set, as a directory (trailing-slash entries) or a file.
	/// </summary>
	void AddPath(ReadOnlySpan<char> path, HashSet<FileReference> files, List<DirectoryReference> directories)
	{
		if (path.EndsWith('/'))
		{
			directories.Add(DirectoryReference.Combine(_rootDir, path.ToString()));
		}
		else
		{
			files.Add(FileReference.Combine(_rootDir, path.ToString()));
		}
	}
}
