// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Queries the working set for files tracked by Lore, using 'lore status --json'.
/// </summary>
class LoreSourceFileWorkingSet : ISourceFileWorkingSet
{
	/// <summary>
	/// Maximum time to wait for the 'lore status' query to complete before giving up
	/// </summary>
	static readonly TimeSpan s_loreStatusTimeout = TimeSpan.FromSeconds(15);

	readonly string _lorePath;
	readonly DirectoryReference _rootDir;
	readonly ISourceFileWorkingSet? _inner;
	readonly ILogger _logger;

	/// <summary>
	/// The set of files and directories reported by 'lore status', queried on first access.
	/// </summary>
	readonly Lazy<(HashSet<FileReference> Files, List<DirectoryReference> Directories)> _workingSet;

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="lorePath">Path to the Lore executable</param>
	/// <param name="rootDir">Root directory to run queries from (typically the directory containing the .lore folder, to ensure all subfolders can be searched)</param>
	/// <param name="inner">An inner working set. This allows supporting multiple Lore repositories (one containing the engine, another containing the project, for example)</param>
	/// <param name="logger">Logger for output</param>
	public LoreSourceFileWorkingSet(string lorePath, DirectoryReference rootDir, ISourceFileWorkingSet? inner, ILogger logger)
	{
		_lorePath = lorePath;
		_rootDir = rootDir;
		_inner = inner;
		_logger = logger;
		_workingSet = new(QueryWorkingSet);

		logger.LogInformation("Using 'lore status' to determine working set for adaptive non-unity build ({RootDir}).", rootDir);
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
	/// Run 'lore status' and collect the files and directories in the working set.
	/// </summary>
	/// <returns>The files and directories reported by Lore, or empty collections if the query fails.</returns>
	(HashSet<FileReference>, List<DirectoryReference>) QueryWorkingSet() => LoreStatusAsync().GetAwaiter().GetResult();

	/// <summary>
	/// Run 'lore status --json' and parse its output into the working set.
	/// </summary>
	/// <returns>The files and directories reported by Lore, or empty collections if the query fails.</returns>
	async Task<(HashSet<FileReference>, List<DirectoryReference>)> LoreStatusAsync()
	{
		try
		{
			HashSet<FileReference> files = [];
			List<DirectoryReference> directories = [];

			using TelemetrySpan _ = UbtTracer.StartActiveSpan("LoreStatus");
			using CancellationTokenSource cts = new(s_loreStatusTimeout);
			using ManagedProcessGroup group = new();
			// --offline avoids contacting the remote (dirty tracking is purely local); --no-pager prevents a pager from blocking captured output.
			using ManagedProcess process = new(group, _lorePath, "status --json --offline --no-pager", _rootDir.FullName, null, ProcessPriorityClass.Normal);
			for (string? line; (line = await process.ReadLineAsync(cts.Token)) != null; )
			{
				AddStatusLine(line, files, directories);
			}
			await process.WaitForExitAsync(cts.Token);
			return (files, directories);
		}
		catch (Exception ex)
		{
			_logger.LogWarning(ex, "Unable to determine lore working set: {Message}", ex.Message);
			return ([], []);
		}
	}

	/// <summary>
	/// Parse a line of 'lore status --json' output and add any referenced paths to the working set.
	/// </summary>
	void AddStatusLine(string line, HashSet<FileReference> files, List<DirectoryReference> directories)
	{
		// Output is line-delimited JSON events; only per-file records ("repositoryStatusFile") carry working-set paths.
		if (!JsonObject.TryParse(line, out JsonObject? record)
			|| !record.TryGetStringField("tagName", out string? tagName)
			|| tagName != "repositoryStatusFile"
			|| !record.TryGetObjectField("data", out JsonObject? data)
			|| !data.TryGetStringField("path", out string? path))
		{
			return;
		}

		bool isDirectory = data.TryGetStringField("type", out string? type) && type == "directory";
		AddPath(path, isDirectory, files, directories);

		// Move/rename entries carry the previous path in 'fromPath'; record both sides.
		if (data.TryGetStringField("fromPath", out string? fromPath) && !String.IsNullOrEmpty(fromPath))
		{
			AddPath(fromPath, isDirectory, files, directories);
		}
	}

	/// <summary>
	/// Add a path from the status output to the working set, as a directory or a file.
	/// </summary>
	void AddPath(string path, bool isDirectory, HashSet<FileReference> files, List<DirectoryReference> directories)
	{
		if (isDirectory)
		{
			directories.Add(DirectoryReference.Combine(_rootDir, path));
		}
		else
		{
			files.Add(FileReference.Combine(_rootDir, path));
		}
	}
}
