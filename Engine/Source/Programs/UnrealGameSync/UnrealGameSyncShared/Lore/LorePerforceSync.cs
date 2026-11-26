// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// Outcome of bringing Perforce's records in line with a workspace in Lore mode
	/// </summary>
	/// <param name="Updated">Files whose have revision was updated</param>
	/// <param name="Resolved">Open files whose base was moved to the workspace's revision</param>
	/// <param name="Errors">Files Perforce reported errors for</param>
	/// <param name="Message">Summary for the user</param>
	public record class LorePerforceSyncResult(int Updated, int Resolved, int Errors, string Message)
	{
		/// <summary>
		/// Whether every file was updated
		/// </summary>
		public bool Succeeded => Errors == 0;
	}

	/// <summary>
	/// Prototype: records still to make after <see cref="LorePerforceSync.RecordSyncedFilesAsync"/>
	/// </summary>
	/// <param name="Pending">Files still pending, including open files and provisional records</param>
	/// <param name="Failed">Files that aren't open or edited and still have no record (Perforce errors, or Perforce couldn't be asked)</param>
	/// <param name="Edited">Files edited without being checked out, whose base is unknown; before a switch, nothing was recorded</param>
	public record class LoreRecordSyncedResult(int Pending, int Failed, IReadOnlyList<string>? Edited = null);

	/// <summary>
	/// What one fstat of the whole workspace says about the files the client has (workspace-relative paths)
	/// </summary>
	/// <param name="NonBinary">Files Perforce doesn't type as binary</param>
	/// <param name="Newer">Files whose have revision was submitted after the changelist asked about</param>
	public record class LoreHaveInfo(HashSet<string> NonBinary, List<string> Newer);

	/// <summary>
	/// Outcome of preparing open files for submit in Lore mode (depot paths)
	/// </summary>
	public sealed class LorePrepareSubmitResult
	{
		/// <summary>
		/// Files whose base already was their revision at the workspace's changelist
		/// </summary>
		public List<string> AlreadyCurrent { get; } = new List<string>();

		/// <summary>
		/// Files whose base was moved forward to the workspace's changelist
		/// </summary>
		public List<string> MovedForward { get; } = new List<string>();

		/// <summary>
		/// The files among <see cref="MovedForward"/> whose base Perforce can't confirm the edits are on: their resolve is left to the user
		/// (<see cref="NeedAttention"/> says so), so nothing resolves them automatically
		/// </summary>
		public List<string> UnverifiedBase { get; } = new List<string>();

		/// <summary>
		/// Files reopened at the workspace's changelist (they were open at a later revision)
		/// </summary>
		public List<string> Reopened { get; } = new List<string>();

		/// <summary>
		/// Files left as they were, with the reason
		/// </summary>
		public List<string> NeedAttention { get; } = new List<string>();

		/// <summary>
		/// The entries of <see cref="NeedAttention"/> Perforce itself flags to the user before it accepts the files (a resolve pending or due,
		/// a move or integration), as opposed to bases it would take as they are
		/// </summary>
		public HashSet<string> FlaggedByPerforce { get; } = new HashSet<string>();

		/// <summary>
		/// Number of Perforce errors
		/// </summary>
		public int Errors { get; set; }

		/// <summary>
		/// Workspace-relative paths of every file open in the workspace (whatever was asked to be prepared), or null if not listed
		/// </summary>
		public HashSet<string>? OpenedPaths { get; internal set; }

		/// <summary>
		/// Number of files open in each pending changelist of the workspace (0 for the default changelist), whatever was asked to be prepared
		/// </summary>
		public Dictionary<int, int> OpenedByChange { get; } = new Dictionary<int, int>();
	}

	/// <summary>
	/// Thrown when a sync went below the changelist Perforce's have table describes, and the have table couldn't be brought down to it:
	/// until a sync succeeds, a checkout from P4V would be based on newer revisions than the disk has, so the sync fails rather than warn
	/// </summary>
	public sealed class LoreHaveFloorException : LoreCommandException
	{
		/// <summary>
		/// Constructor
		/// </summary>
		public LoreHaveFloorException(string message) : base(message)
		{
		}
	}

	/// <summary>
	/// Perforce bookkeeping for workspaces in Lore mode. Lore mode doesn't keep Perforce's have table in step with the files on disk, so
	/// these are the only places it writes to Perforce: recording a file's revision for open files (before a submit, or when a sync changes
	/// them), and repairing the have table when a workspace goes back to Perforce mode. Local files are only modified by Perforce's
	/// automatic resolve of open files a sync changed, as in Perforce mode.
	/// </summary>
	public static class LorePerforceSync
	{
		const int BatchSize = 500;
		const int MaxConnections = 8;

		/// <summary>
		/// The workspace-relative path Lore uses for a file Perforce names in client syntax (//client/path): Perforce escapes '@', '#', '*'
		/// and '%' in client and depot paths (Icon%402x.png), Lore doesn't (Icon@2x.png)
		/// </summary>
		public static string GetRelativePath(string clientFile) => PerforceUtils.UnescapePath(PerforceUtils.GetClientRelativePath(clientFile)).TrimStart('/');

		/// <summary>
		/// Splits paths into batches that can be kept. Not EnumerableExtensions.Batch, which reuses one list for every batch.
		/// </summary>
		internal static List<IReadOnlyList<string>> SplitIntoBatches(IEnumerable<string> paths, int batchSize) => paths.Chunk(batchSize).Select(x => (IReadOnlyList<string>)x).ToList();

		/// <summary>
		/// Whether the Perforce client leaves files writable (allwrite)
		/// </summary>
		public static async Task<bool> IsAllWriteClientAsync(IPerforceConnection perforce, CancellationToken cancellationToken)
		{
			ClientRecord client = await perforce.GetClientAsync(perforce.Settings.ClientName, cancellationToken);
			return client.Options.HasFlag(ClientOptions.AllWrite);
		}

		/// <summary>
		/// Whether Perforce writes the workspace's text files with CRLF line endings (client LineEnd local on Windows, or win). The Lore
		/// mirror has them with LF, as the depot stores them, so switching to Lore mode sets the client to LineEnd share and converts the
		/// files Perforce wrote (see <see cref="LoreLineEndings"/>).
		/// </summary>
		public static async Task<bool> WritesCrlfAsync(IPerforceConnection perforce, CancellationToken cancellationToken)
		{
			ClientRecord client = await perforce.GetClientAsync(perforce.Settings.ClientName, cancellationToken);
			return LoreLineEndings.WritesCrlf(client.LineEnd);
		}

		/// <summary>
		/// Records in Perforce's have table that the workspace has the given files at a changelist, without transferring them (<c>p4 sync -k</c>).
		/// For files open for edit at an older revision, Perforce schedules a resolve, which <see cref="AcceptLocalAsync"/> completes.
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="relativePaths">Paths relative to the workspace root, with forward slashes</param>
		/// <param name="change">Changelist the files are at, or 0 for files the workspace no longer has</param>
		/// <param name="progress">Progress to update, or null</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="maxConnections">Most Perforce connections to use at once</param>
		/// <returns>Number of files Perforce reported errors for</returns>
		public static Task<int> UpdateHaveTableAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativePaths, int change, ProgressValue? progress, ILogger logger, CancellationToken cancellationToken, int maxConnections = MaxConnections)
		{
			if (relativePaths.Count >= DepotPathMinFiles)
			{
				return UpdateHaveTableByDepotPathAsync(perforce, project, relativePaths, change, progress, logger, maxConnections, cancellationToken);
			}
			return UpdateHaveTableByClientPathAsync(perforce, project, relativePaths, change, progress, logger, maxConnections, cancellationToken);
		}

		static Task<int> UpdateHaveTableByClientPathAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativePaths, int change, ProgressValue? progress, ILogger logger, int maxConnections, CancellationToken cancellationToken)
		{
			List<HaveTableBatch> batches = SplitIntoBatches(relativePaths, BatchSize).Select(x => new HaveTableBatch(x, false, x.Count)).ToList();
			return UpdateHaveTableAsync(perforce, project, batches, relativePaths.Count, change, progress, logger, maxConnections, cancellationToken);
		}

		// Updates this large are recorded by depot path and revision (p4 sync -k -L): measured at about 0.035 ms of server CPU per file against
		// 3.4 ms for a client path, which the server maps through the client view one argument at a time
		const int DepotPathMinFiles = 2000;
		const int DepotPathBatchSize = 2000;
		const int FolderLookupBatchSize = 500;

		internal readonly record struct DepotRevision(string DepotFile, int Revision, FileAction Action);

		internal sealed class DepotPathPlan
		{
			public List<(string RelativePath, string DepotFile, string Spec)> Specs { get; } = new List<(string, string, string)>();
			public List<string> ByClientPath { get; } = new List<string>();
			public int AlreadyRecorded { get; set; }
		}

		/// <summary>
		/// Decides how each file is recorded: by depot path and revision, by client path (anything not matched exactly), or not at all
		/// (already recorded at that revision, or with no record to remove). Lookups map workspace-relative paths to the depot file at the
		/// changelist and to the have record; a null value means more than one depot file matched.
		/// </summary>
		internal static DepotPathPlan PlanDepotPathRecords(IEnumerable<string> relativePaths, int change, IReadOnlyDictionary<string, DepotRevision?> atChange, IReadOnlyDictionary<string, DepotRevision?> have, IReadOnlySet<string> failedFolders)
		{
			DepotPathPlan plan = new DepotPathPlan();
			foreach (string path in relativePaths)
			{
				if (failedFolders.Contains(GetFolder(path)))
				{
					plan.ByClientPath.Add(path);
					continue;
				}

				have.TryGetValue(path, out DepotRevision? haveRecord);
				if (change == 0)
				{
					if (!have.ContainsKey(path))
					{
						plan.AlreadyRecorded++;
					}
					else if (haveRecord == null)
					{
						plan.ByClientPath.Add(path);
					}
					else
					{
						plan.Specs.Add((path, haveRecord.Value.DepotFile, $"{haveRecord.Value.DepotFile}#0"));
					}
					continue;
				}

				if (!atChange.TryGetValue(path, out DepotRevision? file) || file == null || file.Value.Action == FileAction.Purge || file.Value.Action == FileAction.Archive)
				{
					plan.ByClientPath.Add(path);
				}
				else if (IsDeleteAction(file.Value.Action))
				{
					// Deleted at the changelist: the record goes, as 'p4 sync -k path@change' removes it
					if (!have.ContainsKey(path))
					{
						plan.AlreadyRecorded++;
					}
					else if (haveRecord == null)
					{
						plan.ByClientPath.Add(path);
					}
					else
					{
						plan.Specs.Add((path, haveRecord.Value.DepotFile, $"{haveRecord.Value.DepotFile}#0"));
					}
				}
				else if (haveRecord != null && haveRecord.Value.Revision == file.Value.Revision && String.Equals(haveRecord.Value.DepotFile, file.Value.DepotFile, StringComparison.OrdinalIgnoreCase))
				{
					plan.AlreadyRecorded++;
				}
				else
				{
					plan.Specs.Add((path, file.Value.DepotFile, $"{file.Value.DepotFile}#{file.Value.Revision}"));
				}
			}
			return plan;
		}

		static bool IsDeleteAction(FileAction action) => action == FileAction.Delete || action == FileAction.MoveDelete || action == FileAction.Purge || action == FileAction.Archive;

		internal static string GetFolder(string relativePath)
		{
			int idx = relativePath.LastIndexOf('/');
			return (idx < 0) ? String.Empty : relativePath.Substring(0, idx);
		}

		// The client view as a depot-to-client map, or null if it can't be applied exactly (overlay mappings, which the parser doesn't model)
		static PerforceViewMap? TryParseClientView(IReadOnlyList<string> view)
		{
			if (view.Count == 0 || view.Any(x => x.TrimStart().StartsWith('+') || x.TrimStart().StartsWith("\"+", StringComparison.Ordinal)))
			{
				return null;
			}
			try
			{
				return PerforceViewMap.Parse(view);
			}
			catch (Exception ex) when (ex is PerforceException || ex is ArgumentException)
			{
				return null;
			}
		}

		static async Task<int> UpdateHaveTableByDepotPathAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativePaths, int change, ProgressValue? progress, ILogger logger, int maxConnections, CancellationToken cancellationToken)
		{
			using PerfTraceScope trace = PerfTrace.Phase("p4_have_update_depot", ("files", relativePaths.Count));
			Stopwatch timer = Stopwatch.StartNew();
			ClientRecord client = await perforce.GetClientAsync(perforce.Settings.ClientName, cancellationToken);
			PerforceViewMap? view = TryParseClientView(client.View);
			if (view == null)
			{
				trace.Set("fallback", "view");
				return await UpdateHaveTableByClientPathAsync(perforce, project, relativePaths, change, progress, logger, maxConnections, cancellationToken);
			}

			logger.LogInformation("Updating Perforce's have table for {Count:N0} files by depot path...", relativePaths.Count);
			List<string> folders = relativePaths.Select(GetFolder).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
			Queue<IReadOnlyList<string>> folderBatches = new Queue<IReadOnlyList<string>>(SplitIntoBatches(folders, FolderLookupBatchSize));
			int numConnections = Math.Max(1, Math.Min(maxConnections, Math.Max(folderBatches.Count, (relativePaths.Count + DepotPathBatchSize - 1) / DepotPathBatchSize)));

			Dictionary<string, DepotRevision?> atChange = new Dictionary<string, DepotRevision?>(StringComparer.OrdinalIgnoreCase);
			Dictionary<string, DepotRevision?> have = new Dictionary<string, DepotRevision?>(StringComparer.OrdinalIgnoreCase);
			HashSet<string> failedFolders = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			HashSet<string> recorded = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			object lockObject = new object();
			int errorsLogged = 0;

			static void Add(Dictionary<string, DepotRevision?> lookup, string path, DepotRevision value)
			{
				// A second depot file for the same path makes the path ambiguous
				lookup[path] = lookup.ContainsKey(path) ? null : value;
			}

			void LogError(PerforceError error)
			{
				if (Interlocked.Increment(ref errorsLogged) <= 10)
				{
					logger.LogWarning("p4: {Error}", error.Data.ToString().Trim());
				}
			}

			async Task LookUpAsync(IPerforceConnection connection)
			{
				for (; ; )
				{
					IReadOnlyList<string>? batch;
					lock (lockObject)
					{
						if (!folderBatches.TryDequeue(out batch))
						{
							return;
						}
					}

					List<string> specs = batch.Select(x => $"{project.ClientRootPath}/{((x.Length > 0) ? PerforceUtils.EscapePath(x) + "/" : "")}*").ToList();
					bool failed = false;
					List<(string, DepotRevision)> foundAtChange = new List<(string, DepotRevision)>();
					if (change != 0)
					{
						// One command for the batch: TryFilesAsync splits its arguments into commands of about 4 KB, each a round trip
						await foreach (PerforceResponse<FilesRecord> response in connection.StreamCommandAsync<FilesRecord>("files", Array.Empty<string>(), specs.Select(x => $"{x}@{change}").ToList(), null, cancellationToken))
						{
							if (response.Succeeded)
							{
								if (view.TryMapFile(response.Data.DepotFile, StringComparison.OrdinalIgnoreCase, out string clientFile))
								{
									foundAtChange.Add((GetRelativePath(clientFile), new DepotRevision(response.Data.DepotFile, response.Data.Revision, response.Data.Action)));
								}
							}
							else if (response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
							{
								failed = true;
								LogError(response.Error);
							}
						}
					}

					List<(string, DepotRevision)> foundHave = new List<(string, DepotRevision)>();
					await foreach (PerforceResponse<HaveRecord> response in connection.TryHaveAsync(specs, cancellationToken))
					{
						if (response.Succeeded)
						{
							foundHave.Add((GetRelativePath(response.Data.ClientFile), new DepotRevision(response.Data.DepotFile, response.Data.HaveRev, FileAction.None)));
						}
						else if (response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
						{
							failed = true;
							LogError(response.Error);
						}
					}

					lock (lockObject)
					{
						if (failed)
						{
							failedFolders.UnionWith(batch);
						}
						foreach ((string path, DepotRevision value) in foundAtChange)
						{
							Add(atChange, path, value);
						}
						foreach ((string path, DepotRevision value) in foundHave)
						{
							Add(have, path, value);
						}
					}
				}
			}

			DepotPathPlan plan;
			int done = 0;
			List<IPerforceConnection> extraConnections = new List<IPerforceConnection>();
			try
			{
				for (int idx = 1; idx < numConnections; idx++)
				{
					extraConnections.Add(await PerforceConnection.CreateAsync(perforce.Settings, logger));
				}
				List<IPerforceConnection> connections = extraConnections.Prepend(perforce).ToList();

				await Task.WhenAll(connections.Select(x => Task.Run(() => LookUpAsync(x), cancellationToken)));
				plan = PlanDepotPathRecords(relativePaths, change, atChange, have, failedFolders);
				trace.Set("lookup_ms", timer.ElapsedMilliseconds);

				Queue<IReadOnlyList<(string RelativePath, string DepotFile, string Spec)>> specBatches = new Queue<IReadOnlyList<(string, string, string)>>(plan.Specs.Chunk(DepotPathBatchSize));
				async Task RecordAsync(IPerforceConnection connection)
				{
					for (; ; )
					{
						IReadOnlyList<(string RelativePath, string DepotFile, string Spec)>? batch;
						lock (lockObject)
						{
							if (!specBatches.TryDequeue(out batch))
							{
								return;
							}
						}

						List<string> batchRecorded = new List<string>();
						await foreach (PerforceResponse<SyncRecord> response in connection.TrySyncAsync(SyncOptions.KeepWorkspaceFiles | SyncOptions.FullDepotSyntax, batch.Select(x => x.Spec).ToList(), cancellationToken))
						{
							if (response.Succeeded)
							{
								batchRecorded.Add(response.Data.DepotFile.ToString());
							}
							else if (response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
							{
								LogError(response.Error);
							}
						}

						lock (lockObject)
						{
							recorded.UnionWith(batchRecorded);
						}
						int numDone = Interlocked.Add(ref done, batch.Count);
						progress?.Set($"Updating Perforce's have table... ({numDone:N0}/{plan.Specs.Count:N0})", (float)numDone / Math.Max(plan.Specs.Count, 1));
					}
				}
				await Task.WhenAll(connections.Select(x => Task.Run(() => RecordAsync(x), cancellationToken)));
			}
			finally
			{
				foreach (IPerforceConnection connection in extraConnections)
				{
					connection.Dispose();
				}
			}

			// The server leaves out files it can't find or that are outside the view without a message, so those go by client path too
			List<string> byClientPath = plan.ByClientPath.Concat(plan.Specs.Where(x => !recorded.Contains(x.DepotFile)).Select(x => x.RelativePath)).ToList();
			int numByDepotPath = plan.Specs.Count - (byClientPath.Count - plan.ByClientPath.Count);
			trace.Set("by_depot_path", numByDepotPath);
			trace.Set("already_recorded", plan.AlreadyRecorded);
			trace.Set("by_client_path", byClientPath.Count);
			logger.LogInformation("Updated Perforce's have table for {Count:N0} files by depot path in {Time:n1}s ({Recorded:N0} already recorded; {ByClientPath:N0} left to record by client path).", numByDepotPath, timer.Elapsed.TotalSeconds, plan.AlreadyRecorded, byClientPath.Count);

			int errors = 0;
			if (byClientPath.Count > 0)
			{
				errors = await UpdateHaveTableByClientPathAsync(perforce, project, byClientPath, change, progress, logger, maxConnections, cancellationToken);
			}
			trace.Set("errors", errors);
			return errors;
		}

		// Paths relative to the workspace root: files, or folders recorded with a wildcard (Files is then how many the folder has)
		sealed record HaveTableBatch(IReadOnlyList<string> Paths, bool Folders, int Files);

		static async Task<int> UpdateHaveTableAsync(IPerforceConnection perforce, ProjectInfo project, List<HaveTableBatch> batchList, int totalFiles, int change, ProgressValue? progress, ILogger logger, int maxConnections, CancellationToken cancellationToken)
		{
			using PerfTraceScope trace = PerfTrace.Phase("p4_have_update", ("files", totalFiles));
			Stopwatch timer = Stopwatch.StartNew();
			string changeSuffix = (change == 0) ? "#none" : "@" + change.ToString(CultureInfo.InvariantCulture);
			int done = 0;
			int errors = 0;
			long lastLoggedMs = 0;
			const long ProgressLogIntervalMs = 15000;

			// The server spends a few milliseconds per file, so large updates are spread over several connections
			Queue<HaveTableBatch> batches = new Queue<HaveTableBatch>(batchList);
			int numConnections = Math.Max(1, Math.Min(maxConnections, batches.Count));
			trace.Set("connections", numConnections);
			if (totalFiles >= 10000)
			{
				logger.LogInformation("Updating Perforce's have table for {Count:N0} files on {Connections} connections...", totalFiles, numConnections);
			}
			List<IPerforceConnection> extraConnections = new List<IPerforceConnection>();
			try
			{
				for (int idx = 1; idx < numConnections; idx++)
				{
					extraConnections.Add(await PerforceConnection.CreateAsync(perforce.Settings, logger));
				}

				object lockObject = new object();
				async Task WorkerAsync(IPerforceConnection connection)
				{
					for (; ; )
					{
						HaveTableBatch? batch;
						lock (lockObject)
						{
							if (!batches.TryDequeue(out batch))
							{
								return;
							}
						}

						List<string> specs = batch.Paths.Select(x => batch.Folders ? $"{project.ClientRootPath}/{((x.Length > 0) ? PerforceUtils.EscapePath(x) + "/" : "")}...{changeSuffix}" : $"{project.ClientRootPath}/{PerforceUtils.EscapePath(x)}{changeSuffix}").ToList();
						await foreach (PerforceResponse<SyncRecord> response in connection.TrySyncAsync(SyncOptions.KeepWorkspaceFiles, specs, cancellationToken))
						{
							if (!response.Succeeded && response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
							{
								int numErrors = Interlocked.Increment(ref errors);
								if (numErrors <= 10)
								{
									logger.LogWarning("p4 sync -k: {Error}", response.Error.Data.ToString().Trim());
								}
							}
						}

						int numDone = Interlocked.Add(ref done, batch.Files);
						progress?.Set($"Updating Perforce's have table... ({numDone:N0}/{totalFiles:N0})", (float)numDone / Math.Max(totalFiles, 1));

						// The log too, for long updates (the progress text isn't in it)
						long nowMs = timer.ElapsedMilliseconds;
						long lastMs = Interlocked.Read(ref lastLoggedMs);
						if (nowMs - lastMs >= ProgressLogIntervalMs && Interlocked.CompareExchange(ref lastLoggedMs, nowMs, lastMs) == lastMs)
						{
							logger.LogInformation("  updated {Done:N0} of {Total:N0} files ({Time:n0}s)...", numDone, totalFiles, timer.Elapsed.TotalSeconds);
						}
					}
				}

				List<Task> workers = new List<Task> { WorkerAsync(perforce) };
				workers.AddRange(extraConnections.Select(x => Task.Run(() => WorkerAsync(x), cancellationToken)));
				await Task.WhenAll(workers);
			}
			finally
			{
				foreach (IPerforceConnection connection in extraConnections)
				{
					connection.Dispose();
				}
			}
			trace.Set("errors", errors);
			logger.LogInformation("Updated Perforce's have table for {Count:N0} files in {Time:n1}s.", totalFiles, timer.Elapsed.TotalSeconds);
			return errors;
		}

		// Largest folder recorded with one wildcard, so big folders are still spread over the connections
		const int MaxFilesPerFolderRecord = 20000;

		// Depth of the folders previewed before recording by folder (eg. Engine/Source/Runtime/Core)
		const int PreviewFolderDepth = 4;

		// Threads looking at the workspace's files on disk
		const int FileCheckThreads = 16;

		/// <summary>
		/// Records the given files at a changelist like <see cref="UpdateHaveTableAsync(IPerforceConnection, ProjectInfo, IReadOnlyList{string}, int, ProgressValue?, ILogger, CancellationToken, int)"/>,
		/// but folders where 'p4 sync -k' would record exactly those files are recorded with one wildcard each, which costs Perforce far less
		/// per file. A preview ('p4 sync -n -k' at the changelist) of the folders holding the files, at <see cref="PreviewFolderDepth"/>
		/// levels, shows what a wildcard would record; the client's whole stream is far bigger than its sync filter. Files above that depth
		/// are recorded by name, and everything is if the preview fails.
		/// </summary>
		static async Task<int> RecordFilesByFolderAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativePaths, int change, ILogger logger, CancellationToken cancellationToken)
		{
			Stopwatch previewTimer = Stopwatch.StartNew();
			List<string> roots = relativePaths.Select(x => x.Split('/')).Where(x => x.Length > PreviewFolderDepth).Select(x => String.Join('/', x.Take(PreviewFolderDepth))).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
			List<(string Path, bool Deleted)> preview = new List<(string, bool)>();
			string changeSuffix = "@" + change.ToString(CultureInfo.InvariantCulture);
			string? previewError = null;

			// Spread over several connections, as the records are
			Queue<IReadOnlyList<string>> previewBatches = new Queue<IReadOnlyList<string>>(SplitIntoBatches(roots, BatchSize));
			int numConnections = Math.Max(1, Math.Min(MaxConnections, previewBatches.Count));
			List<IPerforceConnection> extraConnections = new List<IPerforceConnection>();
			try
			{
				for (int idx = 1; idx < numConnections; idx++)
				{
					extraConnections.Add(await PerforceConnection.CreateAsync(perforce.Settings, logger));
				}

				object lockObject = new object();
				async Task PreviewWorkerAsync(IPerforceConnection connection)
				{
					for (; ; )
					{
						IReadOnlyList<string>? batch;
						lock (lockObject)
						{
							if (previewError != null || !previewBatches.TryDequeue(out batch))
							{
								return;
							}
						}

						List<string> specs = batch.Select(x => $"{project.ClientRootPath}/{PerforceUtils.EscapePath(x)}/...{changeSuffix}").ToList();
						List<(string, bool)> results = new List<(string, bool)>();
						await foreach (PerforceResponse<SyncRecord> response in connection.TrySyncAsync(SyncOptions.PreviewOnly | SyncOptions.KeepWorkspaceFiles, specs, cancellationToken))
						{
							if (response.Succeeded && response.Data.Path.Length > 0)
							{
								results.Add((new FileReference(response.Data.Path.ToString()).MakeRelativeTo(project.LocalRootPath).Replace('\\', '/'), response.Data.Action == SyncAction.Deleted));
							}
							else if (!response.Succeeded && response.Error != null && response.Error.Severity > PerforceSeverityCode.Warning)
							{
								lock (lockObject)
								{
									previewError ??= response.Error.Data.ToString().Trim();
								}
								return;
							}
						}
						lock (lockObject)
						{
							preview.AddRange(results);
						}
					}
				}

				List<Task> workers = new List<Task> { PreviewWorkerAsync(perforce) };
				workers.AddRange(extraConnections.Select(x => Task.Run(() => PreviewWorkerAsync(x), cancellationToken)));
				await Task.WhenAll(workers);
			}
			finally
			{
				foreach (IPerforceConnection connection in extraConnections)
				{
					connection.Dispose();
				}
			}
			if (previewError != null)
			{
				logger.LogInformation("Lore: Perforce couldn't preview the records ({Error}); recording file by file.", previewError);
				return await UpdateHaveTableAsync(perforce, project, relativePaths, change, null, logger, cancellationToken);
			}

			(List<(string Folder, int Files)> folders, List<string> files) = PlanFolderRecords(preview, relativePaths, MaxFilesPerFolderRecord, roots);
			List<HaveTableBatch> batches = folders.Select(x => new HaveTableBatch(new[] { x.Folder }, true, x.Files)).ToList();
			batches.AddRange(SplitIntoBatches(files, BatchSize).Select(x => new HaveTableBatch(x, false, x.Count)));
			logger.LogInformation("Lore: recording {Count:N0} files as {Folders:N0} folders and {Files:N0} single files (preview of {Roots:N0} folders and plan took {Time:n1}s).", relativePaths.Count, folders.Count, files.Count, roots.Count, previewTimer.Elapsed.TotalSeconds);
			return await UpdateHaveTableAsync(perforce, project, batches, relativePaths.Count, change, null, logger, MaxConnections, cancellationToken);
		}

		/// <summary>
		/// Splits files to record into folders to record with a wildcard and single files. A folder qualifies when every file the preview
		/// would record under it is one to record and every record it would remove is of a file not to record, and it has at most
		/// <paramref name="maxFilesPerFolder"/> files; the highest qualifying folders are used. Files to record that the preview doesn't
		/// list (already recorded, or not in the depot) are recorded singly, as before.
		/// </summary>
		/// <param name="preview">What 'p4 sync -k' of the previewed folders would do: workspace-relative path, and whether it removes the record</param>
		/// <param name="relativePaths">The files to record</param>
		/// <param name="maxFilesPerFolder">Largest folder to record with one wildcard</param>
		/// <param name="previewedFolders">The folders the preview covered, or null for the whole workspace: only folders inside them can qualify,
		/// as a folder above them holds files nobody previewed</param>
		internal static (List<(string Folder, int Files)> Folders, List<string> Files) PlanFolderRecords(IReadOnlyList<(string Path, bool Deleted)> preview, IReadOnlyList<string> relativePaths, int maxFilesPerFolder, IReadOnlyCollection<string>? previewedFolders = null)
		{
			HashSet<string>? previewRoots = (previewedFolders == null) ? null : new HashSet<string>(previewedFolders, StringComparer.OrdinalIgnoreCase);
			bool IsPreviewed(string folder) => previewRoots == null || previewRoots.Contains(folder) || GetParentFolders(folder).Any(previewRoots.Contains);
			HashSet<string> toRecord = new HashSet<string>(relativePaths, StringComparer.OrdinalIgnoreCase);
			HashSet<string> previewed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			Dictionary<string, int> counts = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
			HashSet<string> blocked = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach ((string path, bool deleted) in preview)
			{
				bool matches = deleted ? !toRecord.Contains(path) : toRecord.Contains(path);
				if (matches && !deleted)
				{
					previewed.Add(path);
				}
				foreach (string folder in GetParentFolders(path))
				{
					counts[folder] = counts.GetValueOrDefault(folder) + 1;
					if (!matches)
					{
						blocked.Add(folder);
					}
				}
			}

			bool Qualifies(string folder) => !blocked.Contains(folder) && counts.TryGetValue(folder, out int count) && count <= maxFilesPerFolder && IsPreviewed(folder);
			List<(string Folder, int Files)> folders = counts.Keys.Where(x => Qualifies(x) && !GetParentFolders(x + "/").Where(y => y.Length < x.Length).Any(Qualifies)).OrderBy(x => x, StringComparer.OrdinalIgnoreCase).Select(x => (x, counts[x])).ToList();
			HashSet<string> chosen = new HashSet<string>(folders.Select(x => x.Folder), StringComparer.OrdinalIgnoreCase);
			List<string> files = relativePaths.Where(x => !previewed.Contains(x) || !GetParentFolders(x).Any(chosen.Contains)).ToList();
			return (folders, files);
		}

		// The folders a workspace-relative path is in, from the workspace root ("") down
		static IEnumerable<string> GetParentFolders(string path)
		{
			yield return "";
			for (int idx = path.IndexOf('/', StringComparison.Ordinal); idx >= 0; idx = path.IndexOf('/', idx + 1))
			{
				yield return path.Substring(0, idx);
			}
		}

		/// <summary>
		/// Completes the resolves <c>p4 sync -k</c> scheduled for open files by keeping the local file (<c>p4 resolve -ay</c>): in Lore
		/// mode the local file is the user's edit on top of the workspace's revision, so that revision becomes its base. Only for files
		/// that had no resolve pending before, since -ay would also settle those (eg. discard an integration's incoming changes).
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="fileSpecs">Files, in Perforce syntax (escaped)</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <returns>Number of files resolved</returns>
		public static async Task<int> AcceptLocalAsync(IPerforceConnection perforce, IReadOnlyList<string> fileSpecs, ILogger logger, CancellationToken cancellationToken)
		{
			int resolved = 0;
			foreach (IReadOnlyList<string> batch in fileSpecs.Batch(BatchSize))
			{
				PerforceResponseList<ResolveRecord> responses = await perforce.TryResolveAsync(-1, ResolveOptions.AcceptYours, batch.ToList(), cancellationToken);
				foreach (PerforceResponse<ResolveRecord> response in responses)
				{
					if (response.Succeeded)
					{
						resolved++;
					}
					else if (response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
					{
						logger.LogWarning("p4 resolve -ay: {Error}", response.Error.Data.ToString().Trim());
					}
				}
			}
			return resolved;
		}

		/// <summary>
		/// Makes Perforce's record of open files match the workspace in Lore mode, so they submit (or shelve for review) against the right
		/// base. A file checked out in P4V or the editor opens at the stale have revision, but its local content is the user's edits on
		/// top of the workspace's revision, or on top of an older one for files a sync kept unmerged (<see cref="LoreKeptFiles"/>). Each
		/// open file's base is set to its revision at that changelist: forwards with <c>p4 sync -k</c>, then <c>p4 resolve -ay</c> for files
		/// with a known base and an automatic merge for files at the takeover's revision (see below); backwards (Perforce won't move an open
		/// file to an older revision) by reopening it there. Files this can't handle safely are listed for the user instead.
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="settings">The workspace's Lore settings</param>
		/// <param name="change">Changelist the workspace is synced to</param>
		/// <param name="pendingChange">Pending changelist to prepare (0 for the default changelist), or null for every open file</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="onlyPaths">Workspace-relative paths of the only open files to prepare, or null for all</param>
		public static async Task<LorePrepareSubmitResult> PrepareOpenFilesAsync(IPerforceConnection perforce, ProjectInfo project, LoreWorkspaceSettings settings, int change, int? pendingChange, ILogger logger, CancellationToken cancellationToken, IReadOnlyCollection<string>? onlyPaths = null)
		{
			HashSet<string>? onlyPathSet = (onlyPaths == null) ? null : new HashSet<string>(onlyPaths, StringComparer.OrdinalIgnoreCase);
			using PerfTraceScope trace = PerfTrace.Phase("lore_prepare_submit", ("change", change));
			LorePrepareSubmitResult result = new LorePrepareSubmitResult();

			// Open files first: with none (the usual case after a sync) there's nothing else to ask Perforce
			List<OpenedRecord> opened = new List<OpenedRecord>();
			result.OpenedPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			bool openedKnown = true;
			await foreach (PerforceResponse<OpenedRecord> response in perforce.TryOpenedAsync(OpenedOptions.None, FileSpecList.Any, cancellationToken))
			{
				if (response.Succeeded && !String.IsNullOrEmpty(response.Data.ClientFile))
				{
					result.OpenedPaths.Add(GetRelativePath(response.Data.ClientFile));
					int openedChange = Math.Max(response.Data.Change, 0);
					result.OpenedByChange[openedChange] = result.OpenedByChange.GetValueOrDefault(openedChange) + 1;
				}
				else if (!response.Succeeded && response.Error != null && response.Error.Severity > PerforceSeverityCode.Warning)
				{
					openedKnown = false;
				}
				if (response.Succeeded && (pendingChange == null || Math.Max(response.Data.Change, 0) == pendingChange.Value) && (onlyPathSet == null || onlyPathSet.Contains(GetRelativePath(response.Data.ClientFile))))
				{
					opened.Add(response.Data);
				}
			}
			trace.Set("opened", opened.Count);

			// Records of kept files that are neither open nor writable any more hold nothing kept (reverted or submitted, then rewritten by
			// Perforce): a stale record would give a later checkout of the file its old base
			if (onlyPaths == null && openedKnown)
			{
				LoreKeptFiles keptRecords = LoreKeptFiles.Load(project.DataFolder);
				List<string> stale = keptRecords.BaseChanges.Keys.Where(x => !result.OpenedPaths.Contains(x) && IsReadOnly(project, x)).ToList();
				if (stale.Count > 0)
				{
					LoreKeptFiles.Forget(project.DataFolder, stale);
					trace.Set("kept_records_pruned", stale.Count);
				}
			}
			if (opened.Count == 0)
			{
				return result;
			}

			string? clientStream = await perforce.GetCurrentStreamAsync(cancellationToken);
			if (LoreSyncedRecords.IsActive(project.DataFolder) && settings.IsOnOtherStreamThanClient)
			{
				result.NeedAttention.Add($"A switch to {settings.Stream} is pending: sync the workspace first (the sync moves its files and Perforce's records); nothing was changed.");
				return result;
			}
			if (settings.Stream != null && clientStream != null && !String.Equals(settings.Stream, clientStream, StringComparison.OrdinalIgnoreCase))
			{
				result.NeedAttention.Add($"The workspace is on {settings.Stream} in Lore mode, but its Perforce client is on {clientStream}. Preparing a submit after a Lore stream switch isn't supported yet; nothing was changed.");
				return result;
			}

			// Perforce's have revisions must be either the takeover's or the one on disk (see below), so files Lore put back are recorded first
			bool havePending = !await RecordPutBackFilesAsync(perforce, project, Array.Empty<string>(), change, logger, cancellationToken, settings);
			Dictionary<string, int> putBackChanges = havePending ? LoreHavePending.Load(project.DataFolder).Changes : new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
			HashSet<string> pendingPaths = new HashSet<string>(putBackChanges.Keys, StringComparer.OrdinalIgnoreCase);
			// Prototype (LoreSyncedRecords): a confirmed pending record says which changelist's revision is on disk, so it gives the file's base
			// like a kept record; a provisional one doesn't (the transfer that wrote it hasn't been confirmed), so the file is flagged
			// The have table is only trusted once recording's activation repair has finished (it calls this for the open files it changes)
			LoreRecordsPending recordsPending = LoreSyncedRecords.IsActive(project.DataFolder) ? LoreSyncedRecords.LoadPending(project.DataFolder) : new LoreRecordsPending();
			bool recordsSyncedFiles = LoreSyncedRecords.IsActive(project.DataFolder) && recordsPending.RepairChange == 0;
			pendingPaths.UnionWith(recordsPending.Provisional.Keys);

			// The changelist each file's local edits are based on: the workspace's, unless a sync kept the file unmerged
			if (onlyPaths == null)
			{
				// Callers preparing some files (the hand-over after a sync, the repair) correct the bases themselves first
				await CorrectKeptBasesAsync(perforce, project, settings, logger, cancellationToken);
			}
			LoreKeptFiles keptFiles = LoreKeptFiles.Load(project.DataFolder);
			Dictionary<string, int> baseChanges = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
			// Prototype: Lore never writes an open file, so a file open while its record is still to make was opened after Lore wrote it, and
			// P4V may have written it since (a revert): its base is moved, but the resolve is left to the user rather than keeping the file
			HashSet<string> unverifiedBase = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			HashSet<string> putBackBased = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (OpenedRecord file in opened)
			{
				string relativePath = GetRelativePath(file.ClientFile);
				baseChanges[file.DepotFile] = keptFiles.BaseChanges.TryGetValue(relativePath, out int keptBase) ? keptBase : recordsPending.Changes.TryGetValue(relativePath, out int recordBase) ? recordBase : change;
				if (recordsSyncedFiles && recordsPending.Changes.ContainsKey(relativePath))
				{
					unverifiedBase.Add(file.DepotFile);
				}
				else if (recordsSyncedFiles && !keptFiles.BaseChanges.ContainsKey(relativePath) && !recordsPending.Provisional.ContainsKey(relativePath) && putBackChanges.TryGetValue(relativePath, out int putBackChange) && putBackChange > 0)
				{
					// A put-back still to record says which revision Lore wrote, as a pending record does; a later transfer may have rewritten the
					// file at the workspace's changelist, and the older of the two is the base a submit can't undo changes from
					baseChanges[file.DepotFile] = Math.Min(putBackChange, change);
					unverifiedBase.Add(file.DepotFile);
					putBackBased.Add(relativePath);
					pendingPaths.Remove(relativePath);
				}
			}
			string Suffix(string depotFile) => "@" + baseChanges[depotFile].ToString(CultureInfo.InvariantCulture);

			// A file Perforce itself wrote after the takeover (P4V's Get Revision or Get Latest, a revert) and that wasn't put back since
			// has that revision on disk, so the user's edits are on top of it: its open revision is its base already. Only files Perforce
			// never wrote since the takeover are on top of Lore's revision.
			HashSet<string> perforceBase = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			// Files at the takeover's revision: Lore's content, unless Perforce wrote that revision back since (a revert, p4 clean), which
			// the have table can't tell apart. Their base is moved with an automatic merge rather than by keeping the local file (below).
			HashSet<string> takeoverGuess = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			if (recordsSyncedFiles)
			{
				// Syncs record what Lore writes (LoreSyncedRecords), so Perforce had the revision on disk when the file was opened, unless its
				// record is still pending (based on the pending record above, or flagged below)
				foreach (OpenedRecord file in opened.Where(x => !keptFiles.BaseChanges.ContainsKey(GetRelativePath(x.ClientFile)) && (x.Action == FileAction.Edit || x.Action == FileAction.Delete)))
				{
					string relativePath = GetRelativePath(file.ClientFile);
					if (!pendingPaths.Contains(relativePath) && !unverifiedBase.Contains(file.DepotFile))
					{
						perforceBase.Add(file.DepotFile);
					}
				}
			}
			else if (settings.TakeoverChange > 0)
			{
				string takeoverSuffix = "@" + settings.TakeoverChange.ToString(CultureInfo.InvariantCulture);
				List<OpenedRecord> candidates = opened.Where(x => !keptFiles.BaseChanges.ContainsKey(GetRelativePath(x.ClientFile)) && (x.Action == FileAction.Edit || x.Action == FileAction.Delete)).ToList();
				Dictionary<string, int> takeoverRevisions = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
				foreach (IReadOnlyList<OpenedRecord> batch in candidates.Batch(BatchSize))
				{
					await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.Select(x => x.DepotFile + takeoverSuffix).ToList(), cancellationToken))
					{
						if (response.Succeeded && response.Data.DepotFile != null)
						{
							takeoverRevisions[response.Data.DepotFile] = response.Data.HeadRevision;
						}
					}
				}
				// A file whose have revision UGS itself moved (put back at a changelist) and that is still at that revision wasn't written by
				// Perforce: like the rest of Lore's files, its edits are on top of the workspace's revision
				Dictionary<string, int> haveMoved = LoreDriftedFiles.LoadHaveMovedChanges(project.DataFolder);
				Dictionary<string, int> movedRevisions = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
				foreach (IGrouping<int, OpenedRecord> group in candidates.Where(x => haveMoved.GetValueOrDefault(GetRelativePath(x.ClientFile)) > 0).GroupBy(x => haveMoved[GetRelativePath(x.ClientFile)]))
				{
					string movedSuffix = "@" + group.Key.ToString(CultureInfo.InvariantCulture);
					foreach (IReadOnlyList<OpenedRecord> batch in group.Batch(BatchSize))
					{
						await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.Select(x => x.DepotFile + movedSuffix).ToList(), cancellationToken))
						{
							if (response.Succeeded && response.Data.DepotFile != null)
							{
								movedRevisions[response.Data.DepotFile] = response.Data.HeadRevision;
							}
						}
					}
				}

				foreach (OpenedRecord file in candidates)
				{
					if (pendingPaths.Contains(GetRelativePath(file.ClientFile)))
					{
						continue;
					}
					if (movedRevisions.TryGetValue(file.DepotFile, out int movedRevision) && file.Revision == movedRevision)
					{
						continue;
					}
					if (!takeoverRevisions.TryGetValue(file.DepotFile, out int takeoverRevision) || file.Revision != takeoverRevision)
					{
						perforceBase.Add(file.DepotFile);
					}
					else
					{
						takeoverGuess.Add(file.DepotFile);
					}
				}
			}

			// Each file's revision at its base changelist, and the files that already have a resolve pending
			Dictionary<string, FStatRecord> atBase = new Dictionary<string, FStatRecord>(StringComparer.OrdinalIgnoreCase);
			HashSet<string> unresolved = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (IReadOnlyList<OpenedRecord> batch in opened.Batch(BatchSize))
			{
				await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.Where(x => baseChanges[x.DepotFile] > 0).Select(x => x.DepotFile + Suffix(x.DepotFile)).ToList(), cancellationToken))
				{
					if (response.Succeeded && response.Data.DepotFile != null)
					{
						atBase[response.Data.DepotFile] = response.Data;
					}
				}
				await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.OnlyUnresolved, batch.Select(x => x.DepotFile).ToList(), cancellationToken))
				{
					if (response.Succeeded && response.Data.DepotFile != null)
					{
						unresolved.Add(response.Data.DepotFile);
					}
				}
			}

			// Something Perforce itself flags before it accepts the file (see LorePrepareSubmitResult.FlaggedByPerforce)
			void Flag(string message)
			{
				result.NeedAttention.Add(message);
				result.FlaggedByPerforce.Add(message);
			}

			List<string> forward = new List<string>();
			List<OpenedRecord> backward = new List<OpenedRecord>();
			foreach (OpenedRecord file in opened)
			{
				int baseChange = baseChanges[file.DepotFile];
				atBase.TryGetValue(file.DepotFile, out FStatRecord? record);
				bool existsAtBase = record != null && record.HeadAction != FileAction.Delete && record.HeadAction != FileAction.MoveDelete;
				if (unresolved.Contains(file.DepotFile))
				{
					Flag($"{file.DepotFile}: has a resolve pending; resolve it in P4V");
				}
				else if (perforceBase.Contains(file.DepotFile))
				{
					// Perforce wrote this revision itself after the takeover, and the edits are on top of it
					result.AlreadyCurrent.Add(file.DepotFile);
				}
				else if (pendingPaths.Contains(GetRelativePath(file.ClientFile)))
				{
					result.NeedAttention.Add($"{file.DepotFile}: Perforce doesn't know yet which revision is on disk (UGS couldn't tell it, or the sync that wrote it didn't finish); sync again when Perforce is reachable");
				}
				else if (baseChange <= 0)
				{
					result.NeedAttention.Add($"{file.DepotFile}: a sync kept your local edits, but the changelist they're based on isn't known; check the file against the depot in P4V before submitting");
				}
				else if (file.Action == FileAction.Edit || file.Action == FileAction.Delete)
				{
					if (!existsAtBase)
					{
						Flag($"{file.DepotFile}: deleted at CL {baseChange}; Perforce will ask how to resolve it when you submit");
					}
					else if (file.Revision < record!.HeadRevision)
					{
						forward.Add(file.DepotFile);
					}
					else if (file.Revision > record.HeadRevision)
					{
						backward.Add(file);
					}
					else
					{
						result.AlreadyCurrent.Add(file.DepotFile);
					}
				}
				else if (file.Action == FileAction.Add)
				{
					if (existsAtBase)
					{
						// Not flagged by Perforce when the file is deleted at head: it takes the add as a re-add
						result.NeedAttention.Add($"{file.DepotFile}: opened for add, but the file exists at CL {baseChange}");
					}
					else
					{
						result.AlreadyCurrent.Add(file.DepotFile);
					}
				}
				else
				{
					Flag($"{file.DepotFile}: opened for {file.Action.ToString().ToLowerInvariant()}, which isn't handled yet; check it in P4V before submitting");
				}
			}

			// Forwards: record the revision at the base changelist (Perforce schedules a resolve for the open file), then resolve it (below)
			if (forward.Count > 0)
			{
				int syncErrors = 0;
				foreach (IReadOnlyList<string> batch in forward.Batch(BatchSize))
				{
					await foreach (PerforceResponse<SyncRecord> response in perforce.TrySyncAsync(SyncOptions.KeepWorkspaceFiles, batch.Select(x => x + Suffix(x)).ToList(), cancellationToken))
					{
						if (!response.Succeeded && response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
						{
							syncErrors++;
							logger.LogWarning("p4 sync -k: {Error}", response.Error.Data.ToString().Trim());
						}
					}
				}
				result.Errors += syncErrors;

				// After a failed sync only the files Perforce now has at their base moved; the others keep their base and their kept record
				List<string> moved = forward;
				if (syncErrors > 0)
				{
					moved = new List<string>();
					foreach (IReadOnlyList<string> batch in forward.Batch(BatchSize))
					{
						await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.ToList(), cancellationToken))
						{
							if (response.Succeeded && response.Data.DepotFile != null && atBase.TryGetValue(response.Data.DepotFile, out FStatRecord? record) && response.Data.HaveRevision == record.HeadRevision)
							{
								moved.Add(response.Data.DepotFile);
							}
						}
					}
				}
				// Files with a known base (kept, put back) keep the local file. For the takeover-revision guesses an automatic merge (base: the
				// takeover's revision) is right either way: Lore's content already has the changes up to the base changelist, so they merge as
				// identical; content Perforce wrote back gets them merged in. Conflicts and binary files are left to resolve in P4V.
				await AcceptLocalAsync(perforce, moved.Where(x => !takeoverGuess.Contains(x) && !unverifiedBase.Contains(x)).ToList(), logger, cancellationToken);
				foreach (string depotFile in moved.Where(unverifiedBase.Contains))
				{
					result.UnverifiedBase.Add(depotFile);
					result.NeedAttention.Add($"{depotFile}: its base moved to CL {baseChanges[depotFile]}, which Perforce can't confirm your edits are on, so its resolve is left to you: merge it in P4V (not 'accept yours', which can drop changes)");
				}
				List<string> merged = moved.Where(takeoverGuess.Contains).ToList();
				// While recording starts (Keep Perforce in sync with Lore), the merge is left to the user: an automatic one can re-apply hunks
				// they removed by hand
				if (!LoreSyncedRecords.IsActive(project.DataFolder))
				{
					foreach (string depotFile in merged)
					{
						await perforce.TryResolveAsync(-1, ResolveOptions.Automatic, new List<string> { depotFile }, cancellationToken);
					}
				}
				foreach (IReadOnlyList<string> batch in SplitIntoBatches(merged, BatchSize))
				{
					await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.OnlyUnresolved, batch.ToList(), cancellationToken))
					{
						if (response.Succeeded && response.Data.DepotFile != null)
						{
							Flag($"{response.Data.DepotFile}: its base moved to CL {baseChanges[response.Data.DepotFile]}, but the merge with your edits needs resolving in P4V (Perforce has it at the takeover's revision, so whether the file on disk had the newer changes can't be told)");
						}
					}
				}
				result.MovedForward.AddRange(moved);
				HashSet<string> movedSet = new HashSet<string>(moved, StringComparer.OrdinalIgnoreCase);
				foreach (string depotFile in forward.Where(x => !movedSet.Contains(x)))
				{
					result.NeedAttention.Add($"{depotFile}: Perforce couldn't record its base at CL {baseChanges[depotFile]} (see the log); sync again");
				}
			}

			// Backwards: reopen at the revision at the base changelist, keeping the local file, the changelist and the file type
			foreach (OpenedRecord file in backward)
			{
				int fileChange = (file.Change > 0) ? file.Change : -1;
				PerforceResponseList<RevertRecord> reverted = await perforce.TryRevertAsync(-1, null, RevertOptions.KeepWorkspaceFiles, new[] { file.DepotFile }, cancellationToken);
				if (!reverted.Succeeded)
				{
					result.Errors++;
					result.NeedAttention.Add($"{file.DepotFile}: couldn't be reopened at CL {baseChanges[file.DepotFile]} ({reverted[0]}); nothing was changed");
					continue;
				}
				List<PerforceResponse<SyncRecord>> synced = await perforce.TrySyncAsync(SyncOptions.KeepWorkspaceFiles, new[] { file.DepotFile + Suffix(file.DepotFile) }, cancellationToken).ToListAsync(cancellationToken);
				PerforceResponse<SyncRecord>? syncError = synced.FirstOrDefault(x => !x.Succeeded && x.Error != null && x.Error.Generic != PerforceGenericCode.Empty);
				if (syncError != null)
				{
					logger.LogWarning("p4 sync -k: {Error}", syncError.Error!.Data.ToString().Trim());
				}
				bool reopened = (file.Action == FileAction.Delete)
					? (await perforce.TryDeleteAsync(fileChange, DeleteOptions.KeepWorkspaceFiles, new[] { file.DepotFile }, cancellationToken)).Succeeded
					: (await perforce.TryEditAsync(fileChange, file.Type, EditOptions.None, new[] { file.DepotFile }, cancellationToken)).Succeeded;
				if (reopened && syncError != null)
				{
					// Open again, but at the revision it had before, so its kept record stays for the next attempt
					result.Errors++;
					result.NeedAttention.Add($"{file.DepotFile}: Perforce couldn't record its base at CL {baseChanges[file.DepotFile]} (see the log), so it's still open at the newer revision; sync again before submitting");
				}
				else if (reopened)
				{
					result.Reopened.Add(file.DepotFile);
				}
				else
				{
					result.Errors++;
					result.NeedAttention.Add($"{file.DepotFile}: was reverted to reopen it at CL {baseChanges[file.DepotFile]} (your local file is unchanged), but reopening failed; open it again with 'p4 {((file.Action == FileAction.Delete) ? "delete -k" : "edit")}{((fileChange > 0) ? $" -c {fileChange}" : "")}'");
				}
			}

			// Perforce now holds the base of the kept files that were prepared. A kept file whose base is a different revision from the
			// workspace changelist's (eg. kept through a backward sync) keeps its record: without it the next prepare would use the workspace
			// changelist as its base.
			HashSet<string> prepared = new HashSet<string>(result.MovedForward.Concat(result.Reopened).Concat(result.AlreadyCurrent), StringComparer.OrdinalIgnoreCase);
			List<OpenedRecord> preparedKept = opened.Where(x => prepared.Contains(x.DepotFile) && keptFiles.BaseChanges.ContainsKey(GetRelativePath(x.ClientFile))).ToList();
			List<OpenedRecord> otherBase = preparedKept.Where(x => baseChanges[x.DepotFile] != change).ToList();
			Dictionary<string, int> revisionsAtChange = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
			foreach (IReadOnlyList<OpenedRecord> batch in otherBase.Batch(BatchSize))
			{
				await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.Select(x => x.DepotFile + "@" + change.ToString(CultureInfo.InvariantCulture)).ToList(), cancellationToken))
				{
					if (response.Succeeded && response.Data.DepotFile != null)
					{
						revisionsAtChange[response.Data.DepotFile] = response.Data.HeadRevision;
					}
				}
			}
			HashSet<string> keepRecord = new HashSet<string>(otherBase.Where(x => (atBase.TryGetValue(x.DepotFile, out FStatRecord? record) ? record.HeadRevision : 0) != revisionsAtChange.GetValueOrDefault(x.DepotFile)).Select(x => x.DepotFile), StringComparer.OrdinalIgnoreCase);
			bool keptChanged = false;
			foreach (OpenedRecord file in preparedKept.Where(x => !keepRecord.Contains(x.DepotFile)))
			{
				keptChanged |= keptFiles.BaseChanges.Remove(GetRelativePath(file.ClientFile));
			}
			if (keptChanged)
			{
				keptFiles.Save(project.DataFolder);
			}

			// The pending records of the open files prepared at them are made: Perforce has their revision now
			List<string> preparedPending = opened.Where(x => prepared.Contains(x.DepotFile) && recordsPending.Changes.ContainsKey(GetRelativePath(x.ClientFile))).Select(x => GetRelativePath(x.ClientFile)).ToList();
			if (preparedPending.Count > 0)
			{
				LoreRecordsPending latestPending = LoreSyncedRecords.LoadPending(project.DataFolder);
				foreach (string path in preparedPending)
				{
					latestPending.Changes.Remove(path);
				}
				LoreSyncedRecords.SavePending(project.DataFolder, latestPending);
			}
			// Likewise the put-backs they were based on: a later retry would record the put-back's changelist over the base set here
			List<string> preparedPutBacks = opened.Where(x => prepared.Contains(x.DepotFile) && putBackBased.Contains(GetRelativePath(x.ClientFile))).Select(x => GetRelativePath(x.ClientFile)).ToList();
			if (preparedPutBacks.Count > 0)
			{
				LoreHavePending latestPutBacks = LoreHavePending.Load(project.DataFolder);
				foreach (string path in preparedPutBacks)
				{
					latestPutBacks.Changes.Remove(path);
				}
				latestPutBacks.Save(project.DataFolder);
			}

			trace.Set("forward", result.MovedForward.Count);
			trace.Set("reopened", result.Reopened.Count);
			trace.Set("attention", result.NeedAttention.Count);
			return result;
		}

		/// <summary>
		/// Hands the open files a Lore sync kept to Perforce's resolve, as a Perforce mode sync leaves them: each file's base is set to the
		/// changelist its edits are based on (as the open-file check does), then Perforce syncs it to the workspace's new changelist without
		/// touching the local file, which schedules a resolve. With auto-resolve, Perforce merges the files that have no conflicts (writing
		/// the merged file, the only local change made here), as Perforce mode's auto-resolve does. Returns the files left to resolve.
		/// Backward syncs leave open files alone, as Perforce does ("opened at a later revision - not changed").
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="settings">The workspace's Lore settings</param>
		/// <param name="relativePaths">Workspace-relative paths of the open files the sync kept</param>
		/// <param name="baseChange">Changelist the workspace was at before the sync</param>
		/// <param name="change">Changelist the workspace is at now</param>
		/// <param name="autoResolve">Whether to merge the files without conflicts (UGS's auto-resolve option)</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public static async Task<List<FStatRecord>> ResolveKeptOpenFilesAsync(IPerforceConnection perforce, ProjectInfo project, LoreWorkspaceSettings settings, IReadOnlyList<string> relativePaths, int baseChange, int change, bool autoResolve, ILogger logger, CancellationToken cancellationToken)
		{
			List<FStatRecord> unresolved = new List<FStatRecord>();
			if (relativePaths.Count == 0 || change <= baseChange)
			{
				return unresolved;
			}
			using PerfTraceScope trace = PerfTrace.Phase("lore_resolve_open", ("files", relativePaths.Count));

			// The prepare below drops the kept records of files it prepares at baseChange, which is their base here. Only the files Perforce
			// then syncs to the new changelist may lose theirs, so the others' are put back, also if the sync -k fails or is cancelled.
			HashSet<string> handedOver = new HashSet<string>(relativePaths, StringComparer.OrdinalIgnoreCase);
			Dictionary<string, int> keptBefore = LoreKeptFiles.Load(project.DataFolder).BaseChanges.Where(x => handedOver.Contains(x.Key)).ToDictionary(x => x.Key, x => x.Value, StringComparer.OrdinalIgnoreCase);
			HashSet<string> syncedPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			HashSet<string> unverifiedBase = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			List<string> depotFiles;
			try
			{
				LorePrepareSubmitResult prepared = await PrepareOpenFilesAsync(perforce, project, settings, baseChange, null, logger, cancellationToken, relativePaths);
				unverifiedBase.UnionWith(prepared.UnverifiedBase);
				foreach (string message in prepared.NeedAttention)
				{
					logger.LogWarning("  open file kept with your edits: {Message}", message);
				}
				depotFiles = prepared.MovedForward.Concat(prepared.Reopened).Concat(prepared.AlreadyCurrent).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
				if (depotFiles.Count == 0)
				{
					return unresolved;
				}

				string changeSuffix = "@" + change.ToString(CultureInfo.InvariantCulture);
				foreach (IReadOnlyList<string> batch in depotFiles.Batch(BatchSize))
				{
					await foreach (PerforceResponse<SyncRecord> response in perforce.TrySyncAsync(SyncOptions.KeepWorkspaceFiles, batch.Select(x => x + changeSuffix).ToList(), cancellationToken))
					{
						if (!response.Succeeded && response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
						{
							logger.LogWarning("p4 sync -k: {Error}", response.Error.Data.ToString().Trim());
						}
					}
				}
				syncedPaths.UnionWith(await GetFilesAtChangeAsync(perforce, project, depotFiles, change, cancellationToken));
			}
			finally
			{
				LoreKeptFiles kept = LoreKeptFiles.Load(project.DataFolder);
				bool restored = false;
				foreach ((string path, int keptBase) in keptBefore.Where(x => !syncedPaths.Contains(x.Key)))
				{
					restored |= kept.BaseChanges.TryAdd(path, keptBase);
				}
				if (restored)
				{
					kept.Save(project.DataFolder);
				}
			}

			// Files Perforce synced to the new changelist are based on it once resolved; their kept record would send the next prepare back
			// to the old base
			LoreKeptFiles.Forget(project.DataFolder, syncedPaths);
			if (autoResolve)
			{
				// Not the files whose base Perforce couldn't confirm: the prepare left their merge to the user, and an automatic one can re-apply
				// hunks they removed by hand. They stay unresolved, and are reported as such below.
				foreach (string depotFile in depotFiles.Where(x => !unverifiedBase.Contains(x)))
				{
					await perforce.TryResolveAsync(-1, ResolveOptions.Automatic, new List<string> { depotFile }, cancellationToken);
				}
			}
			foreach (IReadOnlyList<string> batch in depotFiles.Batch(BatchSize))
			{
				await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.OnlyUnresolved, batch.ToList(), cancellationToken))
				{
					if (response.Succeeded && response.Data.DepotFile != null)
					{
						unresolved.Add(response.Data);
					}
				}
			}
			trace.Set("handed_over", depotFiles.Count);
			trace.Set("unresolved", unresolved.Count);
			logger.LogInformation("Lore: {Count} open files the sync changed are synced in Perforce, as in Perforce mode; {Unresolved} need resolving{AutoResolve}.", depotFiles.Count, unresolved.Count, autoResolve ? " after the automatic resolve" : "");
			return unresolved;
		}

		/// <summary>
		/// The changelist on disk: the one the Lore instance's revision mirrors (the instance moves only once Lore has written a revision), or
		/// null if Lore can't say. The workspace state's changelist lags it after a sync whose later steps failed or were cancelled.
		/// </summary>
		public static async Task<int?> GetInstanceChangeAsync(ProjectInfo project, LoreWorkspaceSettings settings, ILogger logger, CancellationToken cancellationToken)
		{
			FileReference? executable = LoreCli.FindExecutable();
			if (executable == null)
			{
				return null;
			}
			LoreSession session = await LoreSync.OpenSessionAsync(new LoreCli(executable, null, logger), project.LocalRootPath, settings, logger, cancellationToken);
			return (session.Target.Change > 0) ? session.Target.Change : null;
		}

		/// <summary>
		/// A sync keeps files with the changelist the workspace was at as their base, which is only right if Lore wrote their content. Where
		/// Perforce's have revision isn't one UGS recorded, Perforce wrote the file (eg. P4V's Get Revision) and the edits are based on that
		/// revision. Run before every prepare, so it also covers files kept by syncs that stopped before their Perforce steps.
		/// </summary>
		static async Task CorrectKeptBasesAsync(IPerforceConnection perforce, ProjectInfo project, LoreWorkspaceSettings settings, ILogger logger, CancellationToken cancellationToken)
		{
			if (settings.TakeoverChange <= 0 || settings.IsOnOtherStreamThanClient)
			{
				return;
			}
			LoreKeptFiles keptFiles = LoreKeptFiles.Load(project.DataFolder);
			if (keptFiles.BaseChanges.Count == 0)
			{
				return;
			}
			// UGS records a file at the changelist it put it back at, or else at the takeover's or the have floor's; prepare also moves
			// a kept file to its recorded base. Files waiting to be put back haven't been recorded yet.
			HashSet<string> pending = new HashSet<string>(LoreHavePending.Load(project.DataFolder).Changes.Keys, StringComparer.OrdinalIgnoreCase);
			Dictionary<string, int> haveMoved = LoreDriftedFiles.LoadHaveMovedChanges(project.DataFolder);
			int floor = LoreDriftedFiles.LoadHaveFloor(project.DataFolder);
			// Prototype: a workspace recording synced files records each file Lore writes at the revision on disk, which for a kept file is
			// its record's base; its records still to make aren't in Perforce yet. While recording starts, the repair records at its changelist.
			LoreRecordsPending recordsPending = LoreSyncedRecords.LoadPending(project.DataFolder);
			bool recording = LoreSyncedRecords.IsActive(project.DataFolder);
			if (recording)
			{
				pending.UnionWith(recordsPending.Paths);
			}
			IEnumerable<int> ReferenceChanges(string path)
			{
				int recordBase = keptFiles.BaseChanges.GetValueOrDefault(path);
				if (recording && recordsPending.RepairChange == 0)
				{
					return new[] { recordBase };
				}
				return haveMoved.TryGetValue(path, out int movedChange) ? new[] { movedChange, recordBase, recordsPending.RepairChange } : new[] { settings.TakeoverChange, floor, recordBase, recordsPending.RepairChange };
			}
			List<string> candidates = keptFiles.BaseChanges.Keys.Where(x => !pending.Contains(x)).ToList();
			Dictionary<string, int> bases;
			try
			{
				bases = await GetEditBasesFromHaveTableAsync(perforce, project, candidates, ReferenceChanges, true, logger, cancellationToken);
			}
			catch (PerforceException ex)
			{
				logger.LogWarning("Lore: couldn't check the kept files' revisions in Perforce ({Message}); they keep their recorded bases.", ex.Message);
				return;
			}
			// Without recording, only ever an older base: a newer have revision can come from UGS's own records left half-done (eg. a have
			// floor raise that failed part-way). A workspace recording synced files has no have floor, so either direction is Perforce's write.
			bool trustHaveTable = recording && recordsPending.RepairChange == 0;
			bases = bases.Where(x => trustHaveTable || (keptFiles.BaseChanges.GetValueOrDefault(x.Key) is int recorded && (recorded <= 0 || x.Value < recorded))).ToDictionary(x => x.Key, x => x.Value, StringComparer.OrdinalIgnoreCase);
			if (bases.Count > 0)
			{
				foreach ((string path, int editBase) in bases)
				{
					keptFiles.BaseChanges[path] = editBase;
				}
				keptFiles.Save(project.DataFolder);
				logger.LogInformation("Lore: {Count} kept files are at a revision Perforce wrote (eg. Get Revision); their edits are based on it: {Files}", bases.Count, LoreCheck.Summarize(bases.Keys.ToList()));
			}
		}

		/// <summary>
		/// Perforce bookkeeping after a Lore mode sync: the open files the sync changed are handed to Perforce's resolve
		/// (<see cref="ResolveKeptOpenFilesAsync"/>), then every open file's base is brought in line with the workspace, so a submit, shelve or
		/// review from P4V has the right base. Returns the files left to resolve, and what the user has to do about open files before
		/// submitting them.
		/// </summary>
		public static async Task<(List<FStatRecord> Unresolved, List<string> OpenFilesNeedingAttention)> AfterLoreSyncAsync(IPerforceConnection perforce, ProjectInfo project, LoreWorkspaceSettings settings, IReadOnlyList<string> keptOpenPaths, int baseChange, int change, bool autoResolve, ILogger logger, CancellationToken cancellationToken, LoreSession? session = null)
		{
			List<string> attention = new List<string>();
			using PerfTraceScope trace = PerfTrace.Phase("lore_after_sync_perforce");
			// Before the have floor's steps below, which rewrite have rows (and with them the evidence of a revision Perforce wrote)
			await CorrectKeptBasesAsync(perforce, project, settings, logger, cancellationToken);
			List<FStatRecord> unresolved = await ResolveKeptOpenFilesAsync(perforce, project, settings, keptOpenPaths, baseChange, change, autoResolve, logger, cancellationToken);
			HashSet<string>? openedPaths = null;
			if (!settings.IsOnOtherStreamThanClient)
			{
				try
				{
					LorePrepareSubmitResult prepared = await PrepareOpenFilesAsync(perforce, project, settings, change, null, logger, cancellationToken);
					if (prepared.OpenedPaths != null)
					{
						SaveOpenedAtLastSync(project.DataFolder, prepared.OpenedPaths);
						openedPaths = prepared.OpenedPaths;
					}
					if (prepared.MovedForward.Count > 0 || prepared.Reopened.Count > 0)
					{
						logger.LogInformation("Lore: {Count} open files now have the workspace's revision as their base in Perforce ({Forward} moved forward, {Reopened} reopened at it).", prepared.MovedForward.Count + prepared.Reopened.Count, prepared.MovedForward.Count, prepared.Reopened.Count);
					}
					// Files this sync handed to the resolve are listed as files to resolve already
					HashSet<string> handedOver = new HashSet<string>(unresolved.Where(x => x.DepotFile != null).Select(x => x.DepotFile + ":"), StringComparer.OrdinalIgnoreCase);
					// What Perforce itself stops a submit for is only noted
					foreach (string message in prepared.NeedAttention.Where(prepared.FlaggedByPerforce.Contains))
					{
						logger.LogInformation("  open file: {Message}", message);
					}
					attention.AddRange(prepared.NeedAttention.Where(x => !prepared.FlaggedByPerforce.Contains(x) && !handedOver.Any(x.StartsWith)));
				}
				catch (Exception ex) when (ex is not OperationCanceledException)
				{
					attention.Add($"couldn't check the open files' bases in Perforce ({ex.Message}); sync again before submitting");
				}
			}

			// The have floor is its own safeguard, whatever the setting for open files: a failure fails the sync, rather than leave Perforce believing
			// newer revisions are on disk. A workspace that records synced files (LoreSyncedRecords) keeps the have table at the disk's
			// revisions itself, which the floor's records would undo.
			if (session != null && !LoreSyncedRecords.IsActive(project.DataFolder))
			{
				await KeepHaveTableBehindDiskAsync(perforce, project, settings, session, change, openedPaths, logger, cancellationToken);
			}
			return (unresolved, attention);
		}

		/// <summary>
		/// Prototype (see <see cref="LoreSyncedRecords"/>): after a transfer to <paramref name="transferChange"/> succeeded (or found the
		/// workspace there already), confirms the provisional records it made and drops any left by failed transfers, then records the files
		/// pending in Perforce's have table (<c>sync -k</c>) at the changelist whose revision is on disk. Open files are left pending (a
		/// <c>sync -k</c> would schedule a resolve for them, and the open-file check flags them). Pass 0 to only retry.
		/// </summary>
		public static async Task<LoreRecordSyncedResult> RecordSyncedFilesAsync(IPerforceConnection perforce, ProjectInfo project, LoreWorkspaceSettings settings, int transferChange, ILogger logger, CancellationToken cancellationToken)
		{
			using PerfTraceScope trace = PerfTrace.Phase("lore_record_synced");
			// Records this transfer just made are of content Lore wrote now; the others may be of files rewritten or edited since
			LoreRecordsPending before = LoreSyncedRecords.LoadPending(project.DataFolder);
			HashSet<string> carried = new HashSet<string>(before.Changes.Keys.Where(x => !(transferChange > 0 && before.Provisional.TryGetValue(x, out int provisionalChange) && provisionalChange == transferChange)), StringComparer.OrdinalIgnoreCase);
			if (transferChange > 0)
			{
				// The transfer to it succeeded, so the instance mirrors it
				LoreSyncedRecords.SettleProvisional(project.DataFolder, transferChange);
			}
			LoreRecordsPending pending = LoreSyncedRecords.LoadPending(project.DataFolder);
			trace.Set("files", pending.Changes.Count);
			if (pending.Changes.Count == 0)
			{
				return new LoreRecordSyncedResult(pending.Provisional.Count + pending.PreRecorded.Count, 0);
			}

			// The client maps another stream than the workspace's files (the stream switch's own sync records them, SwitchClientStreamAsync)
			if (settings.IsOnOtherStreamThanClient)
			{
				logger.LogWarning("Lore: the Perforce client is on {ClientStream} and the workspace has {Stream}'s files, so {Count:N0} files aren't recorded in Perforce's have table.", settings.ClientStream, settings.Stream, pending.Changes.Count);
				return new LoreRecordSyncedResult(pending.Changes.Count + pending.Provisional.Count + pending.PreRecorded.Count, pending.Changes.Count);
			}

			HashSet<string>? openedPaths = await TryGetOpenedPathsAsync(perforce, logger, cancellationToken);
			if (openedPaths == null)
			{
				logger.LogWarning("Lore: couldn't list the files open in Perforce; {Count:N0} files wait to be recorded in Perforce's have table (the next sync retries).", pending.Changes.Count);
				return new LoreRecordSyncedResult(pending.Changes.Count + pending.Provisional.Count + pending.PreRecorded.Count, pending.Changes.Count);
			}

			List<string> carriedNotOpen = pending.Changes.Keys.Where(x => carried.Contains(x) && !openedPaths.Contains(x)).ToList();
			(HashSet<string> rewritten, List<string> edited, List<string> unsafeEdited) = await CheckCarriedRecordsAsync(perforce, project, pending.Changes, carriedNotOpen, logger, cancellationToken);
			if (edited.Count > 0 && transferChange <= 0)
			{
				// Before a switch: it stops
				return new LoreRecordSyncedResult(pending.Changes.Count + pending.Provisional.Count + pending.PreRecorded.Count, edited.Count, edited);
			}
			foreach (string path in rewritten)
			{
				pending.Changes.Remove(path);
			}
			// The check compared the files on disk with the instance's revision, so that's the changelist they're recorded at: a stored one may
			// be another (eg. queued at the changelist on disk before a sync back that then kept the file)
			List<string> matched = carriedNotOpen.Where(x => !rewritten.Contains(x) && !edited.Contains(x) && FileReference.Exists(FileReference.Combine(project.LocalRootPath, x))).ToList();
			int? instanceChange = (transferChange > 0) ? transferChange : (matched.Count > 0) ? await GetInstanceChangeAsync(project, settings, logger, cancellationToken) : null;
			if (instanceChange != null)
			{
				foreach (string path in matched)
				{
					pending.Changes[path] = instanceChange.Value;
				}
			}
			if (rewritten.Count > 0)
			{
				logger.LogInformation("Lore: {Count} files Perforce rewrote since Lore wrote them keep the revision it has for them: {Files}", rewritten.Count, LoreCheck.Summarize(rewritten.ToList()));
			}

			Stopwatch timer = Stopwatch.StartNew();
			int recorded = 0;
			HashSet<string> notRecorded = new HashSet<string>(openedPaths.Concat(edited).Concat((instanceChange == null) ? matched : Enumerable.Empty<string>()), StringComparer.OrdinalIgnoreCase);
			foreach (IGrouping<int, string> group in pending.Changes.Where(x => !notRecorded.Contains(x.Key)).GroupBy(x => x.Value, x => x.Key).ToList())
			{
				List<string> paths = group.OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToList();
				int errors = await UpdateHaveTableAsync(perforce, project, paths, group.Key, null, logger, cancellationToken);
				if (errors == 0)
				{
					foreach (string path in paths)
					{
						pending.Changes.Remove(path);
					}
					recorded += paths.Count;
				}
			}
			LoreSyncedRecords.SavePending(project.DataFolder, pending);
			trace.Set("pending", pending.Changes.Count);
			logger.LogInformation("Lore: recorded {Count:N0} files Lore wrote in Perforce's have table in {Time:n1}s{Pending}.", recorded, timer.Elapsed.TotalSeconds, (pending.Changes.Count > 0) ? $"; {pending.Changes.Count:N0} wait (open in Perforce, edited without being checked out, or Perforce reported errors, which the next sync retries)" : "");
			// Edited files wait for the user (CheckCarriedRecordsAsync logged why), not for a retry, unless Perforce may still have them newer
			return new LoreRecordSyncedResult(pending.Changes.Count + pending.Provisional.Count + pending.PreRecorded.Count, pending.Changes.Keys.Count(x => !notRecorded.Contains(x)) + unsafeEdited.Count, edited);
		}

		/// <summary>
		/// Which of the given files (workspace-relative, on disk) no longer have the Lore instance's content: P4V wrote them since Lore did (a
		/// revert, Get Revision), or the user edited them. A record of Lore's revision would then claim content the disk doesn't have; leaving
		/// Perforce's older record can only cost a resolve.
		/// </summary>
		static async Task<HashSet<string>> GetFilesPerforceRewroteAsync(ProjectInfo project, IReadOnlyList<string> relativePaths, ILogger logger, CancellationToken cancellationToken)
		{
			HashSet<string> rewritten = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			// UGS stamps the version files on every sync, so they never have Lore's content (Perforce mode leaves them at the synced revision too)
			HashSet<string> versionFiles = new HashSet<string>(new[] { WorkspaceUpdate.BuildVersionFileName, WorkspaceUpdate.VersionHeaderFileName, WorkspaceUpdate.ObjectVersionFileName }.Select(x => x.TrimStart('/')), StringComparer.OrdinalIgnoreCase);
			List<string> existing = relativePaths.Where(x => !versionFiles.Contains(x) && FileReference.Exists(FileReference.Combine(project.LocalRootPath, x))).ToList();
			FileReference? executable = LoreCli.FindExecutable();
			if (existing.Count == 0 || executable == null)
			{
				return rewritten;
			}
			LoreCli workspace = new LoreCli(executable, project.LocalRootPath, logger);
			string revision = (await workspace.GetStateAsync(cancellationToken)).Revision;
			HashSet<string> unmodified = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (IReadOnlyList<string> batch in SplitIntoBatches(existing, LoreCheck.BatchSize))
			{
				unmodified.UnionWith(await workspace.GetUnmodifiedPathsAsync(batch, revision, cancellationToken));
			}
			rewritten.UnionWith(existing.Where(x => !unmodified.Contains(x)));
			// Batch files keep CRLF where Lore's revision has LF (LoreLineEndings)
			rewritten.ExceptWith(LoreLineEndings.GetUnchangedCrlfBatchFiles(project.LocalRootPath, rewritten));
			if (rewritten.Any(LoreLineEndings.IsBatchFile))
			{
				rewritten.ExceptWith(await LoreLineEndings.GetCrlfOnlyBatchFilesAsync(workspace, project.LocalRootPath, rewritten.ToList(), revision, cancellationToken));
			}
			return rewritten;
		}

		/// <summary>
		/// Prototype: of records carried over from an earlier sync or put-back (files not open), the ones whose files no longer have the Lore
		/// instance's content. Read-only ones P4V rewrote, and Perforce recorded the revision it wrote: their records go. Writable ones were
		/// edited without being checked out, on Lore's revision or on one P4V wrote since: they stay pending, unrecorded.
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="records">The changelist each record is of; an edited file's base is it or Perforce's revision, whichever is older is
		/// the one a submit can't undo changes from, so Perforce's revision is moved down to it when newer (the record stays pending)</param>
		/// <param name="relativePaths">The carried records' paths, relative to the workspace root</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <returns>Also the edited files whose Perforce revision may still be newer than their base (moving it down failed)</returns>
		static async Task<(HashSet<string> Rewritten, List<string> Edited, List<string> Unsafe)> CheckCarriedRecordsAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyDictionary<string, int> records, IReadOnlyList<string> relativePaths, ILogger logger, CancellationToken cancellationToken)
		{
			HashSet<string> mismatched = await GetFilesPerforceRewroteAsync(project, relativePaths, logger, cancellationToken);
			List<string> edited = mismatched.Where(x => !IsReadOnly(project, x)).OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToList();
			mismatched.ExceptWith(edited);
			List<string> unsafeEdited = new List<string>();
			if (edited.Count > 0)
			{
				logger.LogWarning("Lore: {Message}", GetEditedWithoutCheckoutMessage(edited));
				unsafeEdited = await MoveHaveDownToRecordsAsync(perforce, project, edited.ToDictionary(x => x, x => records[x], StringComparer.OrdinalIgnoreCase), logger, cancellationToken);
			}
			return (mismatched, edited, unsafeEdited);
		}

		/// <summary>
		/// Records each file at its changelist where Perforce's have revision is newer than the file's revision there (or the file isn't in
		/// the depot there). Returns the files that may still be ahead: their Perforce state couldn't be read or the record failed.
		/// </summary>
		static async Task<List<string>> MoveHaveDownToRecordsAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyDictionary<string, int> changes, ILogger logger, CancellationToken cancellationToken)
		{
			Dictionary<string, (string DepotFile, int HaveRevision)> haves = new Dictionary<string, (string, int)>(StringComparer.OrdinalIgnoreCase);
			List<string> failed = new List<string>();
			foreach (IReadOnlyList<string> batch in SplitIntoBatches(changes.Keys, BatchSize))
			{
				bool batchFailed = false;
				await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.Select(x => $"{project.ClientRootPath}/{PerforceUtils.EscapePath(x)}").ToList(), cancellationToken))
				{
					if (response.Succeeded && response.Info == null && response.Data.DepotFile != null && response.Data.ClientFile != null)
					{
						haves[new FileReference(response.Data.ClientFile).MakeRelativeTo(project.LocalRootPath).Replace('\\', '/')] = (response.Data.DepotFile, response.Data.HaveRevision);
					}
					else if (!response.Succeeded && response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
					{
						batchFailed = true;
					}
				}
				// Files missing from an answer without errors aren't in the depot or not had: Perforce claims nothing about them
				if (batchFailed)
				{
					failed.AddRange(batch.Where(x => !haves.ContainsKey(x)));
				}
			}
			foreach (IGrouping<int, string> group in changes.Keys.Where(x => haves.TryGetValue(x, out (string, int HaveRevision) have) && have.HaveRevision > 0).GroupBy(x => changes[x]))
			{
				string atChange = "@" + group.Key.ToString(CultureInfo.InvariantCulture);
				Dictionary<string, int> revisionsAtChange = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
				bool lookupFailed = false;
				foreach (IReadOnlyList<string> batch in SplitIntoBatches(group.Select(x => haves[x].DepotFile), BatchSize))
				{
					await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.Select(x => x + atChange).ToList(), cancellationToken))
					{
						if (response.Succeeded && response.Info == null && response.Data.DepotFile != null)
						{
							revisionsAtChange[response.Data.DepotFile] = response.Data.HeadRevision;
						}
						else if (!response.Succeeded && response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
						{
							lookupFailed = true;
						}
					}
				}
				// Without a full answer, a file missing from it may be in the depot at the changelist: recording it there could move it up
				if (lookupFailed)
				{
					failed.AddRange(group.Where(x => !revisionsAtChange.ContainsKey(haves[x].DepotFile)));
				}
				List<string> ahead = group.Where(x => revisionsAtChange.TryGetValue(haves[x].DepotFile, out int revision) ? haves[x].HaveRevision > revision : !lookupFailed).ToList();
				if (ahead.Count > 0)
				{
					if (await UpdateHaveTableAsync(perforce, project, ahead, group.Key, null, logger, cancellationToken) == 0)
					{
						logger.LogInformation("Lore: {Count} of them had a newer revision in Perforce than CL {Change}; Perforce now has them at CL {Change}.", ahead.Count, group.Key, group.Key);
					}
					else
					{
						failed.AddRange(ahead);
					}
				}
			}
			return failed;
		}

		/// <summary>
		/// Prototype: why pending files that were edited without being checked out aren't recorded. Their content can't show whether the
		/// edits are on Lore's revision or on one P4V wrote since, so neither Lore's record nor Perforce's is known to be right.
		/// </summary>
		public static string GetEditedWithoutCheckoutMessage(IReadOnlyList<string> paths) => $"{paths.Count} files Lore wrote were edited without being checked out, so the revision their edits are based on is unknown: {LoreCheck.Summarize(paths.ToList())}. Check them out (the next sync sets their base in Perforce), or overwrite them with Get Revision (Force) in P4V.";

		/// <summary>
		/// Prototype (see <see cref="LoreSyncedRecords"/>): after a Lore stream switch moved the files, moves Perforce to the workspace's
		/// stream as a Perforce mode sync after a stream switch does. While the client still maps the old stream, the records of files no
		/// longer on disk (and of files kept with local edits, so a checkout of them fails rather than open the wrong stream's file) are
		/// dropped; then the client is switched and every file on disk is recorded at the changelist Lore synced to. The files on disk are the
		/// ones Perforce had (the records keep that in line with the disk) and the ones the sync wrote. The settings follow only once that
		/// worked, so a failure fails the sync and the next one retries.
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="workspaceSettings">The workspace's settings, whose Lore settings move to the new stream once Perforce has</param>
		/// <param name="target">The revision Lore synced to</param>
		/// <param name="view">The workspace's Lore view: files outside it on disk weren't moved to the new stream, so they get no record either</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public static async Task SwitchClientStreamAsync(IPerforceConnection perforce, ProjectInfo project, UserWorkspaceSettings workspaceSettings, LoreIndexEntry target, LoreViewMatcher view, ILogger logger, CancellationToken cancellationToken)
		{
			LoreWorkspaceSettings settings = workspaceSettings.Lore!;
			using PerfTraceScope trace = PerfTrace.Phase("lore_switch_client_stream");
			Stopwatch timer = Stopwatch.StartNew();
			logger.LogInformation("Lore: moving Perforce from {ClientStream} to {Stream}, as a Perforce mode sync after a stream switch does...", settings.ClientStream, settings.Stream);

			HashSet<string> candidates = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			await foreach (PerforceResponse<HaveRecord> response in perforce.TryHaveAsync(new List<string> { $"{project.ClientRootPath}/..." }, cancellationToken))
			{
				if (response.Succeeded && !String.IsNullOrEmpty(response.Data.Path))
				{
					candidates.Add(new FileReference(response.Data.Path).MakeRelativeTo(project.LocalRootPath).Replace('\\', '/'));
				}
				else if (!response.Succeeded && response.Error != null && response.Error.Severity > PerforceSeverityCode.Warning)
				{
					throw new LoreHaveFloorException($"Perforce couldn't list the workspace's files ({response.Error.Data.ToString().Trim()}); the next sync retries the stream switch.");
				}
			}
			candidates.UnionWith(LoreSyncedRecords.LoadPending(project.DataFolder).Paths);
			double listSeconds = timer.Elapsed.TotalSeconds;
			HashSet<string> kept = new HashSet<string>(LoreKeptFiles.Load(project.DataFolder).BaseChanges.Keys, StringComparer.OrdinalIgnoreCase);
			string buildVersionFile = WorkspaceUpdate.BuildVersionFileName.TrimStart('/');
			bool IsOnDisk(string path) => !kept.Contains(path) && (view.Matches(path) || String.Equals(path, buildVersionFile, StringComparison.OrdinalIgnoreCase)) && FileReference.Exists(FileReference.Combine(project.LocalRootPath, path));
			// Each file is looked at once (a whole workspace is millions of files)
			string[] ordered = candidates.OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToArray();
			bool[] present = new bool[ordered.Length];
			bool[] writable = new bool[ordered.Length];
			Parallel.For(0, ordered.Length, new ParallelOptions { MaxDegreeOfParallelism = FileCheckThreads, CancellationToken = cancellationToken }, idx =>
			{
				present[idx] = IsOnDisk(ordered[idx]);
				writable[idx] = present[idx] && !IsReadOnly(project, ordered[idx]);
			});
			List<string> onDisk = ordered.Where((x, idx) => present[idx]).ToList();
			List<string> drop = ordered.Where((x, idx) => !present[idx]).ToList();
			// Files edited without being checked out may hold the old stream's revision: like kept files, they get no record on the new one.
			// Only writable files can be (Perforce and Lore leave the others read-only).
			HashSet<string> edited = await GetFilesPerforceRewroteAsync(project, ordered.Where((x, idx) => writable[idx]).ToList(), logger, cancellationToken);
			// Files Perforce keeps writable (+w) that a tool rewrote aren't edits: a Perforce sync overwrites them, so they're recorded on the
			// new stream like the others. If Perforce can't say which they are, they stay edits (no record) rather than be recorded wrongly.
			if (edited.Count > 0)
			{
				HashSet<string>? alwaysWritable = await TryGetAlwaysWritablePathsAsync(perforce, project, edited.ToList(), logger, cancellationToken);
				if (alwaysWritable != null)
				{
					edited.ExceptWith(alwaysWritable);
				}
			}
			if (edited.Count > 0)
			{
				onDisk.RemoveAll(edited.Contains);
				drop.AddRange(edited);
			}
			trace.Set("files", onDisk.Count);
			trace.Set("dropped", drop.Count);
			double checkSeconds = timer.Elapsed.TotalSeconds - listSeconds;

			// A record that couldn't be dropped stays as an old-stream record of a file that isn't on disk: harmless, so only reported
			int dropErrors = await UpdateHaveTableAsync(perforce, project, drop, 0, null, logger, cancellationToken);
			if (dropErrors > 0)
			{
				logger.LogWarning("Lore: Perforce couldn't drop {Count} records of {ClientStream}'s files that aren't on disk.", dropErrors, settings.ClientStream);
			}

			try
			{
				await perforce.SwitchClientToStreamAsync(settings.Stream!, SwitchClientOptions.None, cancellationToken);
			}
			catch (PerforceException ex)
			{
				throw new LoreHaveFloorException($"Perforce couldn't switch the client to {settings.Stream} ({ex.Message}); the next sync retries the stream switch.");
			}
			// From here until the settings are saved the client's records don't describe its stream: syncs redo this whatever the settings
			// say (they may have been switched back and forth since)
			FileReference switchMarker = GetClientSwitchMarker(project.DataFolder);
			await FileReference.WriteAllTextAsync(switchMarker, settings.Stream!, CancellationToken.None);
			LoreSync.FaultPoint("after_client_switch");
			double switchSeconds = timer.Elapsed.TotalSeconds - listSeconds - checkSeconds;
			int errors = await RecordFilesByFolderAsync(perforce, project, onDisk, target.Change, logger, cancellationToken);
			if (errors > 0)
			{
				throw new LoreHaveFloorException($"Perforce couldn't record {errors} files for {settings.Stream} (see the log); the sync fails and the next one retries the stream switch.");
			}

			// The records of the old stream go before the settings move on: once they say the client is on the new stream, the next sync's
			// records apply them to it. Kept files lost their Perforce record above (their base is the old stream's): as after a Perforce
			// mode stream switch, they're the user's files with nothing to compare against.
			List<string> keptDropped = drop.Where(kept.Contains).ToList();
			LoreKeptFiles.Forget(project.DataFolder, keptDropped);
			new LoreHavePending().Save(project.DataFolder);
			LoreDriftedFiles.Clear(project.DataFolder);
			LoreSyncedRecords.SavePending(project.DataFolder, new LoreRecordsPending());
			List<string> editedDropped = keptDropped.Concat(edited).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
			if (editedDropped.Count > 0)
			{
				logger.LogWarning("Lore: {Count} files keep local edits made on {ClientStream} and have no record on {Stream}; reconcile them in P4V to keep the edits, or delete them and sync: {Files}", editedDropped.Count, settings.ClientStream, settings.Stream, LoreCheck.Summarize(editedDropped));
			}

			// Perforce describes the workspace at the changelist Lore synced to now, as after a takeover
			settings.ClientStream = settings.Stream;
			settings.TakeoverChange = target.Change;
			settings.TakeoverRevision = target.Signature;
			if (!workspaceSettings.Save(logger))
			{
				// The marker stays: it's what tells the next sync the client moved but the settings didn't
				throw new LoreHaveFloorException($"Perforce moved the client to {settings.Stream}, but the workspace settings couldn't be saved; the sync fails and the next one retries the stream switch.");
			}
			LoreWorkspaceBackup.Save(project.LocalRootPath, logger);
			FileUtils.ForceDeleteFile(switchMarker);
			logger.LogInformation("Lore: the Perforce client is on {Stream}; recorded {Count:N0} files at CL {Change} and dropped {Dropped:N0} in {Time:n1}s (listing {List:n1}s, checking the files on disk {Check:n1}s, dropping and switching the client {Switch:n1}s, recording {Record:n1}s).", settings.Stream, onDisk.Count, target.Change, drop.Count, timer.Elapsed.TotalSeconds, listSeconds, checkSeconds, switchSeconds, timer.Elapsed.TotalSeconds - listSeconds - checkSeconds - switchSeconds);
		}

		static FileReference GetClientSwitchMarker(DirectoryReference dataFolder) => FileReference.Combine(dataFolder, LoreSyncedRecords.ClientSwitchMarkerName);

		/// <summary>
		/// Prototype: whether a stream switch's sync started writing the new stream's files and stopped before recording them
		/// </summary>
		public static bool IsClientSwitchUnfinished(DirectoryReference dataFolder) => FileReference.Exists(GetClientSwitchMarker(dataFolder));

		/// <summary>
		/// Prototype: a stream switch's sync is about to write the new stream's files
		/// </summary>
		public static void MarkClientSwitchStarted(DirectoryReference dataFolder, string stream) => FileReference.WriteAllText(GetClientSwitchMarker(dataFolder), stream);

		/// <summary>
		/// Prototype: the switch sync that marked itself wrote nothing
		/// </summary>
		public static void ClearClientSwitchStarted(DirectoryReference dataFolder) => FileUtils.ForceDeleteFile(GetClientSwitchMarker(dataFolder));

		static FileReference GetBranchMoveMarker(DirectoryReference dataFolder) => FileReference.Combine(dataFolder, "lore-branch-move-pending.txt");

		/// <summary>
		/// Whether 'ugs switch' put a workspace that doesn't keep Perforce in sync back on its Perforce client's stream and no Lore sync has
		/// moved the files there yet: the disk still has the other stream's files, so Perforce's records mustn't be set from it
		/// </summary>
		public static bool IsBranchMovePending(DirectoryReference dataFolder) => FileReference.Exists(GetBranchMoveMarker(dataFolder));

		/// <summary>
		/// Sets or clears <see cref="IsBranchMovePending"/>
		/// </summary>
		public static void SetBranchMovePending(DirectoryReference dataFolder, bool pending)
		{
			if (pending)
			{
				FileReference.WriteAllText(GetBranchMoveMarker(dataFolder), "");
			}
			else
			{
				FileUtils.ForceDeleteFile(GetBranchMoveMarker(dataFolder));
			}
		}

		/// <summary>
		/// Keeps Perforce's have table from claiming newer revisions than the disk has. Lore mode leaves the have table at the takeover's
		/// changelist, which is safe while the workspace is newer (a checkout then needs a resolve), but not after a sync to an older
		/// changelist: Perforce would believe the newer revisions are on disk, so a file checked out and submitted from P4V before the next
		/// sync would replace the newer revision without a resolve, silently undoing other people's changes. So when a sync goes below
		/// the lowest changelist the have table describes, the files that differ in between are recorded at the sync's changelist with
		/// 'p4 sync -k' (batches of 200 files on two connections; open files are left to the open-file check), and that changelist becomes
		/// the new lowest. A sync back above it raises it again (<see cref="RaiseHaveFloorAsync"/>). If Perforce can't be asked or told on the
		/// way down, it throws <see cref="LoreHaveFloorException"/>, and the next sync tries again.
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="settings">The workspace's Lore settings</param>
		/// <param name="session">The sync's Lore session</param>
		/// <param name="change">Changelist being synced</param>
		/// <param name="openedPaths">The files open in Perforce, if the caller has them; asked for only if the have table needs changing</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		static async Task KeepHaveTableBehindDiskAsync(IPerforceConnection perforce, ProjectInfo project, LoreWorkspaceSettings settings, LoreSession session, int change, HashSet<string>? openedPaths, ILogger logger, CancellationToken cancellationToken)
		{
			int recordedFloor = LoreDriftedFiles.LoadHaveFloor(project.DataFolder);
			int floor = (recordedFloor > 0) ? recordedFloor : settings.TakeoverChange;
			if (floor <= 0 || settings.IsOnOtherStreamThanClient)
			{
				return;
			}
			if (change >= floor)
			{
				if (recordedFloor > 0 && change > recordedFloor)
				{
					await RaiseHaveFloorAsync(perforce, project, settings, session, recordedFloor, change, openedPaths, logger, cancellationToken);
				}
				return;
			}

			using PerfTraceScope trace = PerfTrace.Phase("lore_have_floor", ("floor", floor), ("change", change));
			LoreIndexEntry? floorRevision = await LoreSync.ResolveChangeAsync(session.Index, floor, cancellationToken);
			if (floorRevision == null)
			{
				logger.LogWarning("Lore: couldn't find the mirrored revision for CL {Change} to bring Perforce's records down to the workspace's changelist; the next sync tries again.", floor);
				return;
			}
			string failure = $"The workspace went below CL {floor}, where Perforce's records of its files are, but they couldn't be brought down to CL {change}";
			const string Advice = "Until a sync succeeds, a file checked out in P4V would be based on a newer revision than the one on disk: sync again before checking files out.";
			int errors;
			HashSet<string> paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			try
			{
				foreach (LoreDiffEntry entry in await session.Workspace.DiffRevisionsAsync(session.Target.Signature, floorRevision.Value.Signature, cancellationToken))
				{
					if (entry.IsFile)
					{
						paths.Add(entry.Path);
						if (entry.FromPath != null)
						{
							paths.Add(entry.FromPath);
						}
					}
				}
				HashSet<string> haveMoved = LoreDriftedFiles.LoadHaveMoved(project.DataFolder);
				paths.UnionWith(haveMoved);

				// Open files are left to the open-file check, so they have to be known
				openedPaths ??= await TryGetOpenedPathsAsync(perforce, logger, cancellationToken) ?? throw new LoreHaveFloorException($"{failure}: Perforce couldn't list the files open in it. {Advice}");
				paths.ExceptWith(openedPaths);
				trace.Set("files", paths.Count);

				LoreSync.FaultPoint("have_floor");
				errors = (paths.Count == 0) ? 0 : await UpdateHaveTableAsync(perforce, project, paths.OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToList(), change, null, logger, cancellationToken, maxConnections: 2);
				if (errors == 0)
				{
					LoreDriftedFiles.AddHaveMoved(project.DataFolder, paths.Where(haveMoved.Contains), change);
				}
			}
			catch (Exception ex) when (ex is LoreException or PerforceException or IOException)
			{
				throw new LoreHaveFloorException($"{failure} ({ex.Message.Trim()}). {Advice}");
			}
			trace.Set("errors", errors);
			if (errors == 0)
			{
				LoreDriftedFiles.SaveHaveFloor(project.DataFolder, change);
				logger.LogInformation("Lore: the workspace went below CL {Floor}, where Perforce's records were; {Count} files that differ are now recorded at CL {Change}, so a checkout can't miss newer changes.", floor, paths.Count, change);
			}
			else
			{
				logger.LogWarning("Lore: {Errors} of {Count} files couldn't be recorded at CL {Change} in Perforce; the next sync retries.", errors, paths.Count, change);
			}
		}

		/// <summary>
		/// The way back up from <see cref="KeepHaveTableBehindDiskAsync"/>: once a sync goes above the floor, the files that differ between
		/// the floor and the sync's changelist (or the takeover's, if the sync is above it) are recorded at that changelist, which becomes the
		/// new floor, or the floor goes once it's back at the takeover's. Without it, Perforce kept those files at the floor's revision after the
		/// workspace moved on: neither the takeover's revision nor the one on disk, so the open-file check took them for revisions Perforce
		/// wrote and left a checkout's base stale. Perforce being behind the disk is the safe direction, so a failure here is a warning, and
		/// the next sync retries. Open files are left to the open-file check, and files UGS put back follow every sync already
		/// (<see cref="RecordPutBackFilesAsync"/>).
		/// </summary>
		static async Task RaiseHaveFloorAsync(IPerforceConnection perforce, ProjectInfo project, LoreWorkspaceSettings settings, LoreSession session, int floor, int change, HashSet<string>? openedPaths, ILogger logger, CancellationToken cancellationToken)
		{
			int takeover = settings.TakeoverChange;
			int level = (takeover > 0) ? Math.Min(change, takeover) : change;
			using PerfTraceScope trace = PerfTrace.Phase("lore_have_floor_raise", ("floor", floor), ("level", level));
			if (level <= floor)
			{
				LoreDriftedFiles.ClearHaveFloor(project.DataFolder);
				return;
			}
			try
			{
				LoreIndexEntry? floorRevision = await LoreSync.ResolveChangeAsync(session.Index, floor, cancellationToken);
				LoreIndexEntry? levelRevision = (level == change) ? session.Target : await LoreSync.ResolveChangeAsync(session.Index, level, cancellationToken);
				openedPaths ??= await TryGetOpenedPathsAsync(perforce, logger, cancellationToken);
				if (floorRevision == null || levelRevision == null || openedPaths == null)
				{
					logger.LogWarning("Lore: couldn't bring Perforce's records back up from CL {Floor} to CL {Level} ({Reason}); the next sync retries.", floor, level, (openedPaths == null) ? "Perforce couldn't list the open files" : "no mirrored revision for one of them");
					return;
				}

				HashSet<string> paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
				foreach (LoreDiffEntry entry in await session.Workspace.DiffRevisionsAsync(levelRevision.Value.Signature, floorRevision.Value.Signature, cancellationToken))
				{
					if (entry.IsFile)
					{
						paths.Add(entry.Path);
						if (entry.FromPath != null)
						{
							paths.Add(entry.FromPath);
						}
					}
				}
				paths.ExceptWith(openedPaths);
				paths.ExceptWith(LoreDriftedFiles.LoadHaveMoved(project.DataFolder));
				trace.Set("files", paths.Count);

				int errors = (paths.Count == 0) ? 0 : await UpdateHaveTableAsync(perforce, project, paths.OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToList(), level, null, logger, cancellationToken, maxConnections: 2);
				trace.Set("errors", errors);
				if (errors > 0)
				{
					logger.LogWarning("Lore: {Errors} of {Count} files couldn't be brought back up to CL {Level} in Perforce; the next sync retries.", errors, paths.Count, level);
					return;
				}
				if (level >= takeover)
				{
					LoreDriftedFiles.ClearHaveFloor(project.DataFolder);
				}
				else
				{
					LoreDriftedFiles.SaveHaveFloor(project.DataFolder, level);
				}
				logger.LogInformation("Lore: back above CL {Floor}; {Count} files that differ are recorded at CL {Level} in Perforce again{Back}.", floor, paths.Count, level, (level >= takeover) ? ", the takeover's" : "");
			}
			catch (Exception ex) when (ex is LoreException or PerforceException or IOException)
			{
				logger.LogWarning("Lore: couldn't bring Perforce's records back up from CL {Floor} to CL {Level} ({Message}); the next sync retries.", floor, level, ex.Message.Trim());
			}
		}

		/// <summary>
		/// Records the files open in Perforce at the end of a sync, so the next sync can tell which were reverted or submitted since
		/// </summary>
		public static void SaveOpenedAtLastSync(DirectoryReference dataFolder, IEnumerable<string> openedPaths)
		{
			FileReference record = GetOpenedAtLastSyncFile(dataFolder);
			DirectoryReference.CreateDirectory(record.Directory);
			FileReference.WriteAllBytes(record, System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(openedPaths.OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToList()));
		}

		/// <summary>
		/// Deletes the record of the files open at the last sync (when Perforce mode syncs, or Lore takes over again)
		/// </summary>
		public static void ClearOpenedAtLastSync(DirectoryReference dataFolder) => FileUtils.ForceDeleteFile(GetOpenedAtLastSyncFile(dataFolder));

		/// <summary>
		/// Whether Perforce has any of the given workspace-relative files at a revision submitted after the changelist, other than ones
		/// submitted from this workspace. That's P4V's Get Latest or a sync outside UGS, which may have changed other files too. Files Perforce
		/// wrote at or before the changelist come from a revert, 'p4 clean' or a sync UGS knows about, and say nothing about the rest of the
		/// workspace. Null if Perforce couldn't be asked.
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="relativePaths">Files Perforce wrote, relative to the workspace root</param>
		/// <param name="change">Newest changelist UGS synced the workspace to (or took it over at)</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public static async Task<bool?> HasNewerRevisionsAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativePaths, int change, ILogger logger, CancellationToken cancellationToken)
		{
			using PerfTraceScope trace = PerfTrace.Phase("lore_perforce_newer", ("files", relativePaths.Count));
			try
			{
				// The changelist of each file's have revision (fstat of file#have reports it as the head change)
				Dictionary<int, string> newer = new Dictionary<int, string>();
				foreach (IReadOnlyList<string> batch in relativePaths.Batch(BatchSize))
				{
					await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.Select(x => $"{project.ClientRootPath}/{PerforceUtils.EscapePath(x)}#have").ToList(), cancellationToken))
					{
						if (response.Succeeded && response.Data.DepotFile != null && response.Data.HeadChange > change)
						{
							newer.TryAdd(response.Data.HeadChange, response.Data.DepotFile);
						}
					}
				}
				trace.Set("newer_changes", newer.Count);

				// The workspace's own submits are newer than its changelist without anything being synced
				const int MaxChangesToCheck = 20;
				if (newer.Count > MaxChangesToCheck)
				{
					return true;
				}
				foreach ((int number, string depotFile) in newer)
				{
					List<ChangesRecord> changes = await perforce.GetChangesAsync(ChangesOptions.None, 1, ChangeStatus.Submitted, new List<string> { $"{depotFile}@={number}" }, cancellationToken);
					if (changes.Count == 0 || !String.Equals(changes[0].Client, perforce.Settings.ClientName, StringComparison.OrdinalIgnoreCase))
					{
						logger.LogInformation("Lore: Perforce synced {File} to CL {Change}, after the workspace's CL {WorkspaceChange} (P4V's Get Latest?).", depotFile, number, change);
						return true;
					}
				}
				return false;
			}
			catch (PerforceException ex)
			{
				logger.LogWarning("Couldn't ask Perforce which revisions it wrote: {Message}", ex.Message);
				return null;
			}
		}

		static FileReference GetOpenedAtLastSyncFile(DirectoryReference dataFolder) => FileReference.Combine(dataFolder, "lore-opened.json");

		/// <summary>
		/// The workspace-relative paths of the files that were open in Perforce at the end of the last sync (empty if unknown). When one of
		/// them has changed on disk without being open now, Perforce wrote it on a revert or submit, not behind UGS's back.
		/// </summary>
		public static HashSet<string> LoadOpenedAtLastSync(DirectoryReference dataFolder)
		{
			try
			{
				FileReference record = GetOpenedAtLastSyncFile(dataFolder);
				if (FileReference.Exists(record))
				{
					return new HashSet<string>(System.Text.Json.JsonSerializer.Deserialize<List<string>>(FileReference.ReadAllBytes(record)) ?? new List<string>(), StringComparer.OrdinalIgnoreCase);
				}
			}
			catch (Exception ex) when (ex is System.Text.Json.JsonException || ex is IOException)
			{
			}
			return new HashSet<string>(StringComparer.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Gets the workspace-relative paths of the files open in Perforce, with their open records
		/// </summary>
		public static async Task<Dictionary<string, OpenedRecord>> GetOpenedFilesAsync(IPerforceConnection perforce, CancellationToken cancellationToken)
		{
			Dictionary<string, OpenedRecord> opened = new Dictionary<string, OpenedRecord>(StringComparer.OrdinalIgnoreCase);
			await foreach (PerforceResponse<OpenedRecord> response in perforce.TryOpenedAsync(OpenedOptions.None, FileSpecList.Any, cancellationToken))
			{
				if (response.Succeeded && !String.IsNullOrEmpty(response.Data.ClientFile))
				{
					opened[GetRelativePath(response.Data.ClientFile)] = response.Data;
				}
			}
			return opened;
		}

		/// <summary>
		/// The newest changelist Perforce has the workspace's files at, under the sync paths (the changelist of the newest have revision), or
		/// null if Perforce couldn't say or has none of them. For a Lore sync that was refused for local changes: see
		/// <see cref="LoreSync.TransferAsync"/>.
		/// </summary>
		public static async Task<int?> TryGetNewestHaveChangeAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativeSyncPaths, ILogger logger, CancellationToken cancellationToken)
		{
			try
			{
				List<string> syncPaths = relativeSyncPaths.Select(x => project.ClientRootPath + x + "#have").ToList();
				PerforceResponseList<ChangesRecord> changes = await perforce.TryGetChangesAsync(ChangesOptions.None, 1, ChangeStatus.Submitted, syncPaths, cancellationToken);
				int change = changes.Where(x => x.Succeeded).Select(x => x.Data.Number).DefaultIfEmpty(0).Max();
				return (change > 0) ? change : null;
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				logger.LogWarning("Couldn't ask Perforce which changelist the workspace's files are at: {Message}", ex.Message);
				return null;
			}
		}

		/// <summary>
		/// Gets the workspace-relative paths of the files open in Perforce, or null if Perforce couldn't be asked (eg. the login expired).
		/// Lore mode's syncs use this only when Lore finds locally modified files in the way, so open files are never overwritten.
		/// </summary>
		public static async Task<HashSet<string>?> TryGetOpenedPathsAsync(IPerforceConnection perforce, ILogger logger, CancellationToken cancellationToken)
		{
			HashSet<string> paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			try
			{
				await foreach (PerforceResponse<OpenedRecord> response in perforce.TryOpenedAsync(OpenedOptions.None, FileSpecList.Any, cancellationToken))
				{
					if (response.Succeeded)
					{
						if (!String.IsNullOrEmpty(response.Data.ClientFile))
						{
							paths.Add(GetRelativePath(response.Data.ClientFile));
						}
					}
					else if (response.Error!.Severity > PerforceSeverityCode.Warning)
					{
						// "File(s) not opened on this client." is a warning; anything worse means the list isn't known
						logger.LogWarning("Couldn't list the files open in Perforce: {Message}", response.Error.Data);
						return null;
					}
				}
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				// Includes failing to connect (the connection is made on first use in Lore mode)
				logger.LogWarning("Couldn't list the files open in Perforce: {Message}", ex.Message);
				return null;
			}
			return paths;
		}

		/// <summary>
		/// Tells Perforce the revision on disk of files it wrote outside UGS that Lore mode put back (<c>p4 sync -k</c>), so a have revision
		/// set after the takeover always means the revision on disk. Files that can't be recorded now (eg. Perforce is unreachable) wait in
		/// <see cref="LoreHavePending"/>, which this and the open-file check retry first. Files recorded there before a sync or check put them back
		/// (<see cref="LoreHavePending.Provisional"/>) are recorded at <paramref name="change"/>: callers pass the changelist the workspace's
		/// unedited files are at, after a sync or check that finished. Returns whether nothing is left pending.
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="relativePaths">Workspace-relative paths put back at the changelist</param>
		/// <param name="change">Changelist whose revision is on disk</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="settings">The workspace's Lore settings: if given, files whose have revision UGS moved are also brought to the changelist
		/// (<see cref="MoveHaveMovedFilesAsync"/>), unless the workspace is on another stream than its Perforce client</param>
		public static async Task<bool> RecordPutBackFilesAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyCollection<string> relativePaths, int change, ILogger logger, CancellationToken cancellationToken, LoreWorkspaceSettings? settings = null)
		{
			LoreHavePending pending = LoreHavePending.Load(project.DataFolder);
			HashSet<string> skipped = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			if (LoreSyncedRecords.IsActive(project.DataFolder))
			{
				// Prototype: put-backs carried over from an earlier call may be of files rewritten or edited since (CheckCarriedRecordsAsync), and
				// a provisional one may never have happened (the call stopped before the reset, maybe leaving the file writable)
				LoreKeptFiles keptFiles = LoreKeptFiles.Load(project.DataFolder);
				HashSet<string> putNow = new HashSet<string>(relativePaths, StringComparer.OrdinalIgnoreCase);
				List<string> carried = pending.Changes.Where(x => x.Value > 0 && !putNow.Contains(x.Key) && !keptFiles.BaseChanges.ContainsKey(x.Key)).Select(x => x.Key).ToList();
				if (carried.Count > 0)
				{
					HashSet<string>? opened = await TryGetOpenedPathsAsync(perforce, logger, cancellationToken);
					// The check compares with the instance's revision, so that's the changelist they're recorded at (a later transfer may have
					// rewritten them since their put-back)
					int? instanceChange = (settings == null) ? null : await GetInstanceChangeAsync(project, settings, logger, cancellationToken);
					if (opened == null || instanceChange == null)
					{
						skipped.UnionWith(carried);
					}
					else
					{
						List<string> notOpen = carried.Where(x => !opened.Contains(x)).ToList();
						// A later transfer may have rewritten a put-back file, at the instance's changelist: the older one is the safe base
						Dictionary<string, int> bases = notOpen.ToDictionary(x => x, x => Math.Min(pending.Changes[x], instanceChange.Value), StringComparer.OrdinalIgnoreCase);
						(HashSet<string> rewritten, List<string> edited, _) = await CheckCarriedRecordsAsync(perforce, project, bases, notOpen, logger, cancellationToken);
						foreach (string path in rewritten)
						{
							pending.Changes.Remove(path);
							pending.Provisional.Remove(path);
						}
						foreach (string path in notOpen.Where(x => !rewritten.Contains(x) && !edited.Contains(x)))
						{
							pending.Changes[path] = instanceChange.Value;
							pending.Provisional.Remove(path);
						}
						pending.Save(project.DataFolder);
						skipped.UnionWith(edited);
					}
				}
			}
			if (change > 0)
			{
				// An edited file (writable now) keeps the changelist its put-back went to: the edit is based on it. Files the check above couldn't
				// clear wait for the next call.
				foreach (string path in pending.Provisional.Where(x => !skipped.Contains(x)).ToList())
				{
					FileReference file = FileReference.Combine(project.LocalRootPath, path);
					if (!FileReference.Exists(file) || FileReference.GetAttributes(file).HasFlag(FileAttributes.ReadOnly))
					{
						pending.Changes[path] = change;
					}
					pending.Provisional.Remove(path);
				}
			}
			foreach (string path in relativePaths)
			{
				pending.Changes[path] = change;
				pending.Provisional.Remove(path);
			}
			if (pending.Changes.Count > 0)
			{
				pending.Save(project.DataFolder);
				await UpdatePendingAsync(perforce, project, pending, skipped, logger, cancellationToken);
				pending.Save(project.DataFolder);
			}
			// A workspace recording synced files records each file Lore writes at its changelist; releasing these to the takeover's would undo that
			if (change > 0 && settings != null && !settings.IsOnOtherStreamThanClient && !LoreSyncedRecords.IsActive(project.DataFolder))
			{
				await MoveHaveMovedFilesAsync(perforce, project, pending, change, settings.TakeoverChange, logger, cancellationToken);
			}
			return pending.Changes.Count == 0;
		}

		/// <summary>
		/// Tells Perforce the revision on disk of the files in the pending record (but <paramref name="skipped"/>), removing those it accepts
		/// </summary>
		static async Task UpdatePendingAsync(IPerforceConnection perforce, ProjectInfo project, LoreHavePending pending, IReadOnlySet<string> skipped, ILogger logger, CancellationToken cancellationToken)
		{
			try
			{
				foreach (IGrouping<int, string> group in pending.Changes.Keys.Where(x => !skipped.Contains(x)).ToList().GroupBy(x => pending.Changes[x]))
				{
					if (await UpdateHaveTableAsync(perforce, project, group.ToList(), group.Key, null, logger, cancellationToken) == 0)
					{
						foreach (string path in group)
						{
							pending.Changes.Remove(path);
							pending.Provisional.Remove(path);
						}
						if (group.Key > 0)
						{
							// A workspace keeping Perforce in sync has every file at its revision on disk, so nothing reads this record
							if (!LoreSyncedRecords.IsActive(project.DataFolder))
							{
								LoreDriftedFiles.AddHaveMoved(project.DataFolder, group, group.Key);
							}
						}
						else
						{
							// Files a filter change removed have left the have table: they mustn't be recorded back into it
							LoreDriftedFiles.RemoveHaveMoved(project.DataFolder, group);
						}
					}
				}
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				logger.LogWarning("Couldn't record in Perforce the revision of {Count} files put back at the workspace's revision ({Message}); it's retried by the next sync.", pending.Changes.Count, ex.Message);
			}
		}

		/// <summary>
		/// Keeps the files whose Perforce have revision UGS moved at the workspace's changelist, after a sync to another one. Perforce's have
		/// revision of such a file is the changelist it was put back at, not the takeover's, so neither the lowest-changelist rule (which
		/// only acts below the takeover's changelist) nor a later sync would update it: after a backward sync it would be newer than the disk,
		/// and a checkout and submit would undo the changes in between; after a forward sync, the base of a checkout would be stale. Only files
		/// on disk and read-only are moved: files that are open, kept with the user's edits, writable (edited), missing or still pending are
		/// left as they are. Not after a Lore stream switch: the client still maps the other stream (as for the lowest-changelist rule).
		/// At or above the takeover's changelist they go back to the takeover's revision and leave the record: Perforce then has them as it has
		/// every other file (the open-file check moves a checkout's base on from the takeover's revision), so each costs one 'p4 sync -k', once. The
		/// record only grows otherwise (one P4V Get Latest on a big folder can put back thousands of files), and moving all of it on every sync
		/// would cost seconds each time. Below the takeover's changelist they follow the workspace's changelist, as Perforce mustn't claim
		/// a newer revision than the disk has there.
		/// </summary>
		static async Task MoveHaveMovedFilesAsync(IPerforceConnection perforce, ProjectInfo project, LoreHavePending pending, int change, int takeoverChange, ILogger logger, CancellationToken cancellationToken)
		{
			Dictionary<string, int> haveMoved = LoreDriftedFiles.LoadHaveMovedChanges(project.DataFolder);
			LoreKeptFiles keptFiles = LoreKeptFiles.Load(project.DataFolder);
			List<string> stale = haveMoved.Where(x => x.Value != change && !pending.Changes.ContainsKey(x.Key) && !keptFiles.BaseChanges.ContainsKey(x.Key)).Select(x => x.Key).Where(x => IsReadOnly(project, x)).ToList();
			if (stale.Count == 0)
			{
				return;
			}
			HashSet<string>? opened = await TryGetOpenedPathsAsync(perforce, logger, cancellationToken);
			if (opened == null)
			{
				return;
			}
			stale.RemoveAll(opened.Contains);
			if (stale.Count == 0)
			{
				return;
			}
			bool release = takeoverChange > 0 && change >= takeoverChange;
			int recordAt = release ? takeoverChange : change;
			try
			{
				int errors = await UpdateHaveTableAsync(perforce, project, stale, recordAt, null, logger, cancellationToken);
				if (errors > 0)
				{
					logger.LogWarning("Lore: {Errors} of {Count} files UGS had put back at another changelist couldn't be recorded at CL {Change} in Perforce; the next sync retries.", errors, stale.Count, recordAt);
				}
				else if (release)
				{
					LoreDriftedFiles.RemoveHaveMoved(project.DataFolder, stale);
					logger.LogInformation("Lore: {Count} files UGS had put back at another changelist are back at the takeover's revision (CL {Change}) in Perforce, as every other file is.", stale.Count, recordAt);
				}
				else
				{
					LoreDriftedFiles.AddHaveMoved(project.DataFolder, stale, change);
					logger.LogInformation("Lore: {Count} files UGS had put back at another changelist are recorded at CL {Change} in Perforce, the workspace's.", stale.Count, change);
				}
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				logger.LogWarning("Lore: couldn't record {Count} files UGS had put back at another changelist at CL {Change} in Perforce ({Message}); the next sync retries.", stale.Count, recordAt, ex.Message);
			}
		}

		static bool IsReadOnly(ProjectInfo project, string relativePath)
		{
			FileReference file = FileReference.Combine(project.LocalRootPath, relativePath);
			return FileReference.Exists(file) && FileReference.GetAttributes(file).HasFlag(FileAttributes.ReadOnly);
		}

		/// <summary>
		/// Which of the given workspace-relative files Perforce keeps writable (file type with the +w modifier, eg. binary+w), or null if
		/// Perforce couldn't be asked
		/// </summary>
		public static Task<HashSet<string>?> TryGetAlwaysWritablePathsAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativePaths, ILogger logger, CancellationToken cancellationToken)
		{
			return TryGetPathsOfTypeAsync(perforce, project, relativePaths, IsAlwaysWritableType, logger, cancellationToken);
		}

		/// <summary>
		/// Which of the given workspace-relative files Perforce types as text (written with the client's line endings), or null if Perforce
		/// couldn't say
		/// </summary>
		public static Task<HashSet<string>?> TryGetTextPathsAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativePaths, ILogger logger, CancellationToken cancellationToken)
		{
			return TryGetPathsOfTypeAsync(perforce, project, relativePaths, IsTextType, logger, cancellationToken);
		}

		static async Task<HashSet<string>?> TryGetPathsOfTypeAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativePaths, Func<string?, bool> isType, ILogger logger, CancellationToken cancellationToken)
		{
			HashSet<string> paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			try
			{
				foreach (IReadOnlyList<string> batch in relativePaths.Batch(BatchSize))
				{
					await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.ClientFileInPerforceSyntax, batch.Select(x => $"{project.ClientRootPath}/{PerforceUtils.EscapePath(x)}").ToList(), cancellationToken))
					{
						if (response.Succeeded && response.Data.ClientFile != null && isType(response.Data.HeadType))
						{
							paths.Add(GetRelativePath(response.Data.ClientFile));
						}
					}
				}
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				logger.LogWarning("Couldn't get the files' types from Perforce: {Message}", ex.Message);
				return null;
			}
			return paths;
		}

		/// <summary>
		/// The workspace-relative paths of every file the client has whose Perforce type isn't binary (text, unicode, utf8, utf16 and their
		/// variants), from one fstat of the whole workspace; null if Perforce couldn't say. Only these are candidates for line-ending
		/// conversion: Perforce writes binary files as they are stored, so converting one makes it differ from Perforce and from Lore.
		/// </summary>
		public static async Task<HashSet<string>?> TryGetNonBinaryPathsAsync(IPerforceConnection perforce, ProjectInfo project, ILogger logger, CancellationToken cancellationToken)
		{
			return (await TryGetHaveInfoAsync(perforce, project, Int32.MaxValue, logger, cancellationToken))?.NonBinary;
		}

		/// <summary>
		/// What one fstat of the whole workspace says about the files the client has: the workspace-relative paths Perforce doesn't type as
		/// binary (<see cref="TryGetNonBinaryPathsAsync"/>), and the ones whose have revision was submitted after <paramref name="newerThan"/>
		/// (P4V's Get Latest, a sync outside UGS, or a submit from this workspace). Null if Perforce couldn't say.
		/// </summary>
		public static async Task<LoreHaveInfo?> TryGetHaveInfoAsync(IPerforceConnection perforce, ProjectInfo project, int newerThan, ILogger logger, CancellationToken cancellationToken)
		{
			using PerfTraceScope trace = PerfTrace.Phase("p4_file_types");
			Stopwatch timer = Stopwatch.StartNew();
			HashSet<string> paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			List<string> newer = new List<string>();
			int total = 0;
			try
			{
				await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.ClientFileInPerforceSyntax, new List<string> { $"{project.ClientRootPath}/...#have" }, cancellationToken))
				{
					if (response.Succeeded && response.Data.ClientFile != null)
					{
						total++;
						if (!IsBinaryType(response.Data.HeadType))
						{
							paths.Add(GetRelativePath(response.Data.ClientFile));
						}
						// fstat of file#have reports the have revision's changelist as the head change
						if (response.Data.HeadChange > newerThan)
						{
							newer.Add(GetRelativePath(response.Data.ClientFile));
						}
					}
					else if (!response.Succeeded && response.Error != null && response.Error.Severity > PerforceSeverityCode.Warning)
					{
						logger.LogWarning("Couldn't get the files' types from Perforce ({Message}); text files are told apart by their content.", response.Error.Data.ToString().Trim());
						return null;
					}
				}
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				logger.LogWarning("Couldn't get the files' types from Perforce ({Message}); text files are told apart by their content.", ex.Message);
				return null;
			}
			trace.Set("files", total);
			trace.Set("newer", newer.Count);
			logger.LogInformation("Perforce types {Count:N0} of {Total:N0} files as text (not binary); asked in {Time:n1}s.", paths.Count, total, timer.Elapsed.TotalSeconds);
			return new LoreHaveInfo(paths, newer);
		}

		/// <summary>
		/// Syncs workspace-relative files to a changelist with a plain 'p4 sync' (Perforce writes each file and its have record, and removes
		/// files that don't exist at the changelist). Returns Perforce's error messages, empty if every file synced.
		/// </summary>
		public static async Task<List<string>> SyncFilesAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativePaths, int change, ILogger logger, CancellationToken cancellationToken)
		{
			using PerfTraceScope trace = PerfTrace.Phase("p4_sync_files", ("files", relativePaths.Count));
			Stopwatch timer = Stopwatch.StartNew();
			List<string> errors = new List<string>();
			foreach (IReadOnlyList<string> batch in relativePaths.Batch(BatchSize))
			{
				List<string> specs = batch.Select(x => $"{project.ClientRootPath}/{PerforceUtils.EscapePath(x)}@{change}").ToList();
				await foreach (PerforceResponse<SyncRecord> response in perforce.TrySyncAsync(SyncOptions.None, specs, cancellationToken))
				{
					if (!response.Succeeded && response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
					{
						errors.Add(response.Error.Data.ToString().Trim());
					}
				}
			}
			trace.Set("errors", errors.Count);
			logger.LogInformation("Synced {Count:N0} files to CL {Change} with Perforce in {Time:n1}s.", relativePaths.Count, change, timer.Elapsed.TotalSeconds);
			return errors;
		}

		static bool IsBinaryType(string? type)
		{
			if (type == null)
			{
				return false;
			}
			int plus = type.IndexOf('+', StringComparison.Ordinal);
			string baseType = (plus >= 0) ? type.Substring(0, plus) : type;
			return baseType.EndsWith("binary", StringComparison.OrdinalIgnoreCase) || baseType.Equals("symlink", StringComparison.OrdinalIgnoreCase) || baseType.Equals("apple", StringComparison.OrdinalIgnoreCase) || baseType.Equals("resource", StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Whether a Perforce file type is text Perforce writes with the client's line endings (text, unicode and utf8, including their old
		/// names such as ktext and xtext); binary and utf16 files are written as they are
		/// </summary>
		public static bool IsTextType(string? type)
		{
			if (type == null)
			{
				return false;
			}
			int plus = type.IndexOf('+', StringComparison.Ordinal);
			string baseType = (plus >= 0) ? type.Substring(0, plus) : type;
			return baseType.EndsWith("text", StringComparison.OrdinalIgnoreCase) || baseType.EndsWith("unicode", StringComparison.OrdinalIgnoreCase) || baseType.EndsWith("utf8", StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Whether a Perforce file type has the +w (always writable) modifier
		/// </summary>
		public static bool IsAlwaysWritableType(string? type)
		{
			int plus = type?.IndexOf('+', StringComparison.Ordinal) ?? -1;
			return plus >= 0 && type!.Substring(plus + 1).Contains('w', StringComparison.Ordinal);
		}

		/// <summary>
		/// Prototype: Clean Workspace for a workspace keeping Perforce in sync with Lore (<see cref="LoreSyncedRecords"/>). Rebuilds Perforce's
		/// have table from the disk after anything left it out of step (eg. an interrupted sync): the files Lore changed since the takeover and
		/// the files with records still to make are recorded at the changelist on disk where they have the Lore instance's content. Files open
		/// in Perforce (prepare sets their bases), kept with the user's edits (lore-kept.json has their bases) and files Perforce wrote (it has
		/// their revision) are left out; files edited without being checked out only have Perforce moved down (CheckCarriedRecordsAsync). No
		/// file on disk changes.
		/// </summary>
		public static async Task<LorePerforceSyncResult> RebuildHaveTableAsync(IPerforceConnection perforce, ProjectInfo project, LoreWorkspaceSettings settings, ILogger logger, CancellationToken cancellationToken, ProgressValue? progress = null)
		{
			if (!LoreSyncedRecords.IsActive(project.DataFolder))
			{
				throw new LoreCommandException("This workspace doesn't keep Perforce in sync with Lore yet (it starts on the workspace's first Lore sync); sync it first.");
			}
			if (LoreSyncedRecords.LoadPending(project.DataFolder).RepairChange != 0)
			{
				throw new LoreCommandException("The workspace is still starting to keep Perforce in sync with Lore; sync it first.");
			}
			if (settings.IsOnOtherStreamThanClient || IsClientSwitchUnfinished(project.DataFolder))
			{
				throw new LoreCommandException("A stream switch isn't finished; sync the workspace first.");
			}
			if (LoreSync.HasUnfinishedTransfer(project) || LoreViewChange.Load(project.DataFolder) != null)
			{
				throw new LoreCommandException("A sync was interrupted while Lore was writing files or changing the sync filter; sync the workspace first (it finishes or undoes that), then clean it.");
			}
			if (settings.TakeoverRevision == null)
			{
				throw new LoreCommandException("The workspace's Lore settings don't record the revision Lore took it over at.");
			}
			FileReference executable = LoreCli.FindExecutable() ?? throw new LoreCommandException($"lore.exe was not found on the PATH; set {LoreCli.ExecutableEnvVarName} to its location.");
			LoreCli workspace = new LoreCli(executable, project.LocalRootPath, logger);
			LoreInstanceState instance = await workspace.GetStateAsync(cancellationToken);
			int change = await GetInstanceChangeAsync(project, settings, logger, cancellationToken) ?? throw new LoreCommandException("Couldn't find which changelist the workspace's Lore revision mirrors.");
			HashSet<string> opened = await TryGetOpenedPathsAsync(perforce, logger, cancellationToken) ?? throw new LoreCommandException("Couldn't ask Perforce which files are open.");

			HashSet<string> paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			if (instance.Revision != settings.TakeoverRevision)
			{
				List<LoreDiffEntry> diff = (await workspace.DiffRevisionsAsync(settings.TakeoverRevision, instance.Revision, cancellationToken)).Where(x => x.IsFile).ToList();
				paths.UnionWith(diff.Select(x => x.Path).Concat(diff.Where(x => x.FromPath != null).Select(x => x.FromPath!)));
			}
			LoreRecordsPending recordsPending = LoreSyncedRecords.LoadPending(project.DataFolder);
			LoreHavePending putBacks = LoreHavePending.Load(project.DataFolder);
			paths.UnionWith(recordsPending.Paths.Concat(putBacks.Changes.Keys));
			// Records at 0 take files a filter change removed out of the have table; they're left to the next sync
			HashSet<string> removedByFilter = new HashSet<string>(recordsPending.Changes.Concat(putBacks.Changes).Where(x => x.Value == 0).Select(x => x.Key), StringComparer.OrdinalIgnoreCase);
			LoreKeptFiles keptFiles = LoreKeptFiles.Load(project.DataFolder);
			List<string> candidates = paths.Where(x => !opened.Contains(x) && !keptFiles.BaseChanges.ContainsKey(x) && !removedByFilter.Contains(x)).OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToList();
			logger.LogInformation("Checking {Count:N0} files Lore changed or has records for against the Lore instance (CL {Change})...", candidates.Count, change);
			progress?.Set("Checking files against the Lore instance...", 0.0f);

			Dictionary<string, int> changes = candidates.ToDictionary(x => x, _ => change, StringComparer.OrdinalIgnoreCase);
			(HashSet<string> rewritten, List<string> edited, List<string> unsafeEdited) = await CheckCarriedRecordsAsync(perforce, project, changes, candidates, logger, cancellationToken);
			List<string> toRecord = candidates.Where(x => !rewritten.Contains(x) && !edited.Contains(x)).ToList();
			int errors = await UpdateHaveTableAsync(perforce, project, toRecord, change, progress, logger, cancellationToken);
			if (errors == 0)
			{
				// What was recorded, or found written by Perforce, needs no record any more
				HashSet<string> done = new HashSet<string>(toRecord.Concat(rewritten), StringComparer.OrdinalIgnoreCase);
				LoreRecordsPending latest = LoreSyncedRecords.LoadPending(project.DataFolder);
				foreach (string path in done)
				{
					latest.Changes.Remove(path);
					latest.Provisional.Remove(path);
					latest.PreRecorded.Remove(path);
				}
				LoreSyncedRecords.SavePending(project.DataFolder, latest);
				LoreHavePending latestPutBacks = LoreHavePending.Load(project.DataFolder);
				foreach (string path in done)
				{
					latestPutBacks.Changes.Remove(path);
					latestPutBacks.Provisional.Remove(path);
				}
				latestPutBacks.Save(project.DataFolder);
			}
			errors += unsafeEdited.Count;

			// Open files still waiting for a record get their base as after a sync
			List<string> openPending = paths.Where(x => opened.Contains(x) && !removedByFilter.Contains(x)).ToList();
			int attention = 0;
			if (openPending.Count > 0)
			{
				LorePrepareSubmitResult prepared = await PrepareOpenFilesAsync(perforce, project, settings, change, null, logger, cancellationToken, openPending);
				foreach (string line in prepared.NeedAttention)
				{
					logger.LogWarning("  open file: {Message}", line);
				}
				attention = prepared.NeedAttention.Count;
				errors += prepared.Errors;
			}
			string message = $"Recorded {toRecord.Count:N0} files in Perforce's have table at CL {change}; {rewritten.Count:N0} files Perforce wrote keep its revision" + ((edited.Count > 0) ? $"; {edited.Count:N0} files edited without being checked out are left as they are (see the log)" : "") + ((attention > 0) ? $"; {attention} open files need attention (see the log)" : "") + ((errors > 0) ? $"; {errors} errors" : "") + ".";
			return new LorePerforceSyncResult(toRecord.Count, 0, errors, message);
		}

		/// <summary>
		/// Brings Perforce's have table in line with the files on disk, for a workspace going back to Perforce mode: the files Lore changed
		/// since it took the workspace over are recorded at the workspace's changelist, except files a sync kept with the user's edits,
		/// which are recorded at the changelist their edits are based on. Open files among them get that base as the open-file check sets it,
		/// and a resolve to the workspace's changelist if their base is older, as a Perforce sync would have left them.
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="settings">The workspace's Lore settings (takeover revision and stream)</param>
		/// <param name="change">Changelist the workspace is synced to</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="progress">Progress to update, if any</param>
		public static async Task<LorePerforceSyncResult> RepairHaveTableAsync(IPerforceConnection perforce, ProjectInfo project, LoreWorkspaceSettings settings, int change, ILogger logger, CancellationToken cancellationToken, ProgressValue? progress = null)
		{
			using PerfTraceScope trace = PerfTrace.Phase("lore_return_to_perforce", ("change", change));
			FileReference executable = LoreCli.FindExecutable() ?? throw new LoreTakeoverException($"lore.exe was not found on the PATH; set {LoreCli.ExecutableEnvVarName} to its location.");
			LoreCli workspace = new LoreCli(executable, project.LocalRootPath, logger);
			LoreInstanceState instance = await workspace.GetStateAsync(cancellationToken);

			if (settings.TakeoverRevision == null)
			{
				throw new LoreTakeoverException("The workspace's Lore settings don't record the revision Lore took it over at, so the files Perforce doesn't know about can't be worked out. Sync the workspace through Perforce with 'ugs sync -Clobber' instead.");
			}
			string? clientStream = await perforce.GetCurrentStreamAsync(cancellationToken);
			// 'ugs switch' moves the client before the have table, so the client being on the workspace's stream doesn't mean the switch is done
			if (LoreSyncedRecords.IsActive(project.DataFolder) && settings.IsOnOtherStreamThanClient)
			{
				throw new LoreTakeoverException($"A switch to {settings.Stream} is pending: sync the workspace first (the sync moves its files and Perforce's records), or run 'ugs switch {settings.ClientStream}'.");
			}
			if (settings.Stream != null && clientStream != null && !String.Equals(settings.Stream, clientStream, StringComparison.OrdinalIgnoreCase))
			{
				if (LoreSyncedRecords.IsActive(project.DataFolder) && String.Equals(settings.ClientStream, clientStream, StringComparison.OrdinalIgnoreCase))
				{
					throw new LoreTakeoverException($"A switch to {settings.Stream} is pending: sync the workspace first (the sync moves its Perforce client), or run 'ugs switch {clientStream}'.");
				}
				throw new LoreTakeoverException($"Lore has the workspace on {settings.Stream}, but its Perforce client is on {clientStream}. Switching back after a Lore stream switch isn't supported yet.");
			}
			List<string> paths = new List<string>();
			// Prototype: a workspace recording synced files has each file Lore wrote recorded at its revision on disk, and files Perforce wrote
			// since at the revision Perforce wrote; re-recording Lore's changes at the workspace's changelist would claim the latter are Lore's.
			// Only the kept, put-back and pending files below need recording then. (While recording starts, the have table is the takeover's.)
			bool haveTableRecorded = LoreSyncedRecords.IsActive(project.DataFolder) && LoreSyncedRecords.LoadPending(project.DataFolder).RepairChange == 0;
			if (haveTableRecorded)
			{
				logger.LogInformation("Perforce's have table has the files Lore wrote (recorded as they were synced); recording the kept and pending files at CL {Change}.", change);
			}
			else if (instance.Revision != settings.TakeoverRevision)
			{
				List<LoreDiffEntry> diff = (await workspace.DiffRevisionsAsync(settings.TakeoverRevision, instance.Revision, cancellationToken)).Where(x => x.IsFile).ToList();
				paths.AddRange(diff.Select(x => x.Path).Concat(diff.Where(x => x.FromPath != null).Select(x => x.FromPath!)).Distinct(StringComparer.OrdinalIgnoreCase));
				logger.LogInformation("Lore changed {Count:N0} files since it took the workspace over at CL {Takeover}; recording them at CL {Change} in Perforce.", paths.Count, settings.TakeoverChange, change);
			}

			await CorrectKeptBasesAsync(perforce, project, settings, logger, cancellationToken);

			// Files a sync kept with the user's edits are based on another changelist (lore-kept.json), even when Lore is back at the takeover's
			// revision, and so are files put back that Perforce hasn't been told about yet
			LoreKeptFiles keptFiles = LoreKeptFiles.Load(project.DataFolder);
			LoreHavePending pending = LoreHavePending.Load(project.DataFolder);
			// Files whose have revision UGS moved are at the changelist they were put back at, which may not be the workspace's either
			paths = paths.Concat(keptFiles.BaseChanges.Keys).Concat(pending.Changes.Keys).Concat(haveTableRecorded ? Enumerable.Empty<string>() : LoreDriftedFiles.LoadHaveMoved(project.DataFolder)).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
			// Files a sync filter change removed (pending at 0) leave the have table
			HashSet<string> removedByFilter = new HashSet<string>(pending.Changes.Where(x => x.Value == 0).Select(x => x.Key), StringComparer.OrdinalIgnoreCase);

			// Files without the Lore instance's content aren't recorded at its changelist (CheckCarriedRecordsAsync): read-only ones Perforce
			// wrote (a revert, Get Revision) keep its revision; files edited without being checked out stop a switch back, and are left out
			// while recording starts, Perforce only moved down. Open files go through prepare below; kept files keep their bases.
			HashSet<string>? openNow = await TryGetOpenedPathsAsync(perforce, logger, cancellationToken);
			if (openNow == null)
			{
				return new LorePerforceSyncResult(0, 0, 1, "Couldn't list the files open in Perforce, so the files Lore changed can't be checked.");
			}
			bool recordingStarts = LoreSyncedRecords.IsActive(project.DataFolder) && !haveTableRecorded;
			List<string> toCheck = paths.Where(x => !keptFiles.BaseChanges.ContainsKey(x) && !openNow.Contains(x) && !removedByFilter.Contains(x)).ToList();
			Dictionary<string, int> bases = toCheck.ToDictionary(x => x, x => pending.Changes.TryGetValue(x, out int putBack) ? Math.Min(putBack, change) : change, StringComparer.OrdinalIgnoreCase);
			(HashSet<string> rewritten, List<string> edited, _) = await CheckCarriedRecordsAsync(perforce, project, bases, toCheck, logger, cancellationToken);
			if (edited.Count > 0 && !recordingStarts)
			{
				return new LorePerforceSyncResult(0, 0, edited.Count, GetEditedWithoutCheckoutMessage(edited));
			}
			HashSet<string> leftOut = new HashSet<string>(rewritten.Concat(edited), StringComparer.OrdinalIgnoreCase);
			if (leftOut.Count > 0)
			{
				paths.RemoveAll(leftOut.Contains);
				if (rewritten.Count > 0)
				{
					foreach (string path in rewritten)
					{
						pending.Changes.Remove(path);
					}
					pending.Save(project.DataFolder);
				}
			}
			trace.Set("files", paths.Count);
			if (paths.Count == 0)
			{
				return new LorePerforceSyncResult(0, 0, 0, "Perforce's have table already matches the workspace.");
			}
			Dictionary<string, int> keptBases = new Dictionary<string, int>(keptFiles.BaseChanges, StringComparer.OrdinalIgnoreCase);
			int BaseOf(string path) => (keptBases.TryGetValue(path, out int keptBase) && keptBase > 0) ? keptBase : removedByFilter.Contains(path) ? 0 : change;

			// Open files Lore changed: their base is set as the open-file check does (the changelist their edits are based on). Those based on an
			// older changelist are then synced to the workspace's without touching the local file, so Perforce schedules the resolve a
			// Perforce mode sync would have, and the next sync's auto-resolve merges them.
			Dictionary<string, OpenedRecord> opened = await GetOpenedFilesAsync(perforce, cancellationToken);
			List<string> openedChanged = paths.Where(opened.ContainsKey).ToList();
			int errors = 0;
			int resolved = 0;
			if (openedChanged.Count > 0)
			{
				// Files with a resolve pending (eg. a conflict from a Lore sync's hand-over) are already as a Perforce sync leaves them
				HashSet<string> unresolved = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
				foreach (IReadOnlyList<string> batch in openedChanged.Batch(BatchSize))
				{
					await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.OnlyUnresolved, batch.Select(x => opened[x].DepotFile).ToList(), cancellationToken))
					{
						if (response.Succeeded && response.Data.DepotFile != null)
						{
							unresolved.Add(response.Data.DepotFile);
						}
					}
				}
				openedChanged.RemoveAll(x => unresolved.Contains(opened[x].DepotFile));
			}
			if (openedChanged.Count > 0)
			{
				LorePrepareSubmitResult prepared = await PrepareOpenFilesAsync(perforce, project, settings, change, null, logger, cancellationToken, openedChanged);
				// While recording starts, what Perforce itself stops a submit for doesn't stop it (the files keep their open state)
				List<string> blocking = prepared.NeedAttention.Where(x => !recordingStarts || !prepared.FlaggedByPerforce.Contains(x)).ToList();
				if (blocking.Count > 0 || prepared.Errors > 0)
				{
					throw new LoreTakeoverException(recordingStarts
						? $"{blocking.Count + prepared.Errors} of the {openedChanged.Count} open files Lore changed need attention before UGS can start keeping Perforce in sync with Lore: {String.Join("; ", blocking.Take(3))}. The next sync tries again."
						: $"{blocking.Count + prepared.Errors} of the {openedChanged.Count} open files Lore changed need attention before switching back to Perforce: {String.Join("; ", blocking.Take(3))}. The workspace stays in Lore mode.");
				}
				openedChanged.RemoveAll(x => prepared.FlaggedByPerforce.Any(m => m.StartsWith(opened[x].DepotFile + ":", StringComparison.OrdinalIgnoreCase)));
				string changeSuffix = "@" + change.ToString(CultureInfo.InvariantCulture);
				List<string> behind = openedChanged.Where(x => BaseOf(x) < change).Select(x => opened[x].DepotFile + changeSuffix).ToList();
				foreach (IReadOnlyList<string> batch in behind.Batch(BatchSize))
				{
					await foreach (PerforceResponse<SyncRecord> response in perforce.TrySyncAsync(SyncOptions.KeepWorkspaceFiles, batch.ToList(), cancellationToken))
					{
						if (!response.Succeeded && response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
						{
							errors++;
							logger.LogWarning("p4 sync -k: {Error}", response.Error.Data.ToString().Trim());
						}
					}
				}
				// Based on the workspace's changelist once resolved: a kept record would send the next prepare back to the old base
				List<string> behindDepotFiles = openedChanged.Where(x => BaseOf(x) < change).Select(x => opened[x].DepotFile).ToList();
				LoreKeptFiles.Forget(project.DataFolder, await GetFilesAtChangeAsync(perforce, project, behindDepotFiles, change, cancellationToken));
				resolved = openedChanged.Count;
				logger.LogInformation("{Count} open files Lore changed now have their base in Perforce; {Behind} of them have a resolve pending, as after a Perforce sync.", openedChanged.Count, behind.Count);
			}

			// The other files: at the workspace's changelist, except files kept with the user's edits, which stay at the revision their
			// edits are based on, so a Perforce sync asks before overwriting them, as in Perforce mode
			List<string> notOpen = paths.Where(x => !opened.ContainsKey(x)).ToList();
			// Prototype: while recording starts, from here on the have table has records above the takeover
			LoreSync.FaultPoint("repair_before_record");
			LoreSyncedRecords.MarkRepairStarted(project.DataFolder);
			LoreSync.FaultPoint("repair_after_mark");
			foreach (IGrouping<int, string> group in notOpen.GroupBy(BaseOf))
			{
				errors += await UpdateHaveTableAsync(perforce, project, group.ToList(), group.Key, progress, logger, cancellationToken);
			}
			int numKeptBehind = notOpen.Count(x => keptBases.TryGetValue(x, out int keptBase) && keptBase > 0 && keptBase < change);
			if (errors == 0)
			{
				// Perforce now has the put-back files. The kept records stay until the workspace leaves Lore mode (ForgetKeptFiles): a later
				// sync in Lore mode still needs their bases.
				new LoreHavePending().Save(project.DataFolder);
			}
			trace.Set("errors", errors);
			trace.Set("opened", openedChanged.Count);
			string message = $"Recorded {paths.Count:N0} files in Perforce's have table at CL {change}" + ((numKeptBehind > 0) ? $" ({numKeptBehind} files with your kept edits at the changelist they're based on)" : "") + ((openedChanged.Count > 0) ? $", including {openedChanged.Count} open files" : "") + ((errors > 0) ? $"; {errors} errors" : "") + ".";
			return new LorePerforceSyncResult(paths.Count, resolved, errors, message);
		}

		/// <summary>
		/// Drops the kept files' bases once the workspace is in Perforce mode, where Perforce's have table holds them (<see cref="RepairHaveTableAsync"/>)
		/// </summary>
		public static void ForgetKeptFiles(ProjectInfo project) => new LoreKeptFiles().Save(project.DataFolder);

		/// <summary>
		/// The workspace-relative paths of the given depot files whose have revision is their revision at <paramref name="change"/>. Used after
		/// 'p4 sync -k' to tell which files it moved: for open files Perforce only answers with messages ("is opened and not being changed",
		/// "must resolve"), not records.
		/// </summary>
		static async Task<HashSet<string>> GetFilesAtChangeAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyCollection<string> depotFiles, int change, CancellationToken cancellationToken)
		{
			Dictionary<string, int> revisionsAtChange = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
			string atChange = "@" + change.ToString(CultureInfo.InvariantCulture);
			foreach (IReadOnlyList<string> batch in SplitIntoBatches(depotFiles, BatchSize))
			{
				await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.Select(x => x + atChange).ToList(), cancellationToken))
				{
					if (response.Succeeded && response.Info == null && response.Data.DepotFile != null)
					{
						revisionsAtChange[response.Data.DepotFile] = response.Data.HeadRevision;
					}
				}
			}
			HashSet<string> atChangePaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (IReadOnlyList<string> batch in SplitIntoBatches(depotFiles, BatchSize))
			{
				await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.ToList(), cancellationToken))
				{
					if (response.Succeeded && response.Info == null && response.Data.DepotFile != null && response.Data.ClientFile != null && revisionsAtChange.TryGetValue(response.Data.DepotFile, out int revision) && response.Data.HaveRevision == revision)
					{
						atChangePaths.Add(new FileReference(response.Data.ClientFile).MakeRelativeTo(project.LocalRootPath).Replace('\\', '/'));
					}
				}
			}
			return atChangePaths;
		}

		/// <summary>
		/// For files with local edits, the changelist of the revision Perforce has for them, where that isn't the revision at any of the
		/// changelists UGS records files at (<paramref name="referenceChanges"/>, eg. the takeover's): Perforce wrote it (eg. P4V's Get Revision),
		/// so their edits are based on it. Used for the kept records when a workspace comes back to Lore mode (Perforce mode holds the bases in
		/// the have table only) and before preparing a submit.
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="relativePaths">Paths of the files with local edits, relative to the workspace root</param>
		/// <param name="referenceChanges">For each path, the changelists whose revision Perforce has when UGS recorded the file</param>
		/// <param name="includeOpen">Whether to include open files; otherwise they're left out (and all files are, if Perforce can't say which are open)</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public static async Task<Dictionary<string, int>> GetEditBasesFromHaveTableAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativePaths, Func<string, IEnumerable<int>> referenceChanges, bool includeOpen, ILogger logger, CancellationToken cancellationToken)
		{
			Dictionary<string, int> bases = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
			if (relativePaths.Count == 0)
			{
				return bases;
			}
			HashSet<string> opened = includeOpen ? new HashSet<string>(StringComparer.OrdinalIgnoreCase) : (await TryGetOpenedPathsAsync(perforce, logger, cancellationToken) ?? new HashSet<string>(relativePaths, StringComparer.OrdinalIgnoreCase));
			Dictionary<string, (string Path, int HaveRevision)> haves = new Dictionary<string, (string, int)>(StringComparer.OrdinalIgnoreCase);
			foreach (IReadOnlyList<string> batch in SplitIntoBatches(relativePaths.Where(x => !opened.Contains(x)), BatchSize))
			{
				await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.Select(x => $"{project.ClientRootPath}/{PerforceUtils.EscapePath(x)}").ToList(), cancellationToken))
				{
					if (response.Succeeded && response.Data.DepotFile != null && response.Data.ClientFile != null && response.Data.HaveRevision > 0)
					{
						haves[response.Data.DepotFile] = (new FileReference(response.Data.ClientFile).MakeRelativeTo(project.LocalRootPath).Replace('\\', '/'), response.Data.HaveRevision);
					}
				}
			}
			// The revisions UGS would have recorded for each file; a file missing at a changelist adds none. Files Perforce couldn't be asked
			// about are left out rather than taken as written by Perforce.
			Dictionary<string, HashSet<int>> recorded = haves.Keys.ToDictionary(x => x, x => new HashSet<int>(), StringComparer.OrdinalIgnoreCase);
			HashSet<string> unknown = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (IGrouping<int, string> group in haves.SelectMany(x => referenceChanges(x.Value.Path).Where(c => c > 0).Distinct().Select(c => (Change: c, DepotFile: x.Key))).GroupBy(x => x.Change, x => x.DepotFile))
			{
				string atChange = "@" + group.Key.ToString(CultureInfo.InvariantCulture);
				foreach (IReadOnlyList<string> batch in SplitIntoBatches(group, BatchSize))
				{
					await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.Select(x => x + atChange).ToList(), cancellationToken))
					{
						if (response.Succeeded && response.Data.DepotFile != null && recorded.TryGetValue(response.Data.DepotFile, out HashSet<int>? revisions))
						{
							revisions.Add(response.Data.HeadRevision);
						}
						else if (!response.Succeeded && response.Error != null && response.Error.Generic != PerforceGenericCode.Empty)
						{
							unknown.UnionWith(batch);
						}
					}
				}
			}
			List<string> behind = haves.Where(x => !unknown.Contains(x.Key) && !recorded[x.Key].Contains(x.Value.HaveRevision)).Select(x => x.Key).ToList();
			foreach (IReadOnlyList<string> batch in SplitIntoBatches(behind, BatchSize))
			{
				await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.None, batch.Select(x => $"{x}#{haves[x].HaveRevision}").ToList(), cancellationToken))
				{
					if (response.Succeeded && response.Data.DepotFile != null && response.Data.HeadChange > 0 && haves.TryGetValue(response.Data.DepotFile, out (string Path, int) have))
					{
						bases[have.Path] = response.Data.HeadChange;
					}
				}
			}
			return bases;
		}
	}
}
