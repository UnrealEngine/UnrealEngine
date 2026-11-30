// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Enumeration;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// The Lore side of a workspace in Lore mode, for the steps that follow a transfer: the CLI, the workspace's instance, the bare
	/// monitor instance, the mirror's changelist index and the revision the workspace is synced to
	/// </summary>
	public sealed class LoreSession
	{
		/// <summary>
		/// Lore settings for the workspace
		/// </summary>
		public LoreWorkspaceSettings Settings { get; }

		/// <summary>
		/// The workspace's instance
		/// </summary>
		public LoreCli Workspace { get; }

		/// <summary>
		/// The bare monitor instance in the shared store, used for history and for reading files without syncing them
		/// </summary>
		public LoreCli Monitor { get; }

		/// <summary>
		/// Changelist index for the mirror branch
		/// </summary>
		public LoreRevisionIndex Index { get; }

		/// <summary>
		/// Revision the workspace is synced to (or being synced to), and the changelist it mirrors
		/// </summary>
		public LoreIndexEntry Target { get; }

		/// <summary>
		/// The shared store
		/// </summary>
		public DirectoryReference StoreDir { get; }

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreSession(LoreWorkspaceSettings settings, LoreCli workspace, LoreCli monitor, LoreRevisionIndex index, LoreIndexEntry target, DirectoryReference storeDir)
		{
			Settings = settings;
			Workspace = workspace;
			Monitor = monitor;
			Index = index;
			Target = target;
			StoreDir = storeDir;
		}

		/// <summary>
		/// Reads a file at the target revision without syncing it (it doesn't need to be in the workspace's view). Returns null if the
		/// file doesn't exist at that revision. Contents are cached in the store, keyed by revision.
		/// </summary>
		/// <param name="path">Path relative to the repository root, with forward slashes</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public async Task<byte[]?> ReadFileAsync(string path, CancellationToken cancellationToken)
		{
			string relativePath = path.TrimStart('/');
			FileReference cacheFile = FileReference.Combine(LoreSync.GetMonitorRoot(StoreDir), "files", Target.Signature.Substring(0, Math.Min(16, Target.Signature.Length)), relativePath);
			if (FileReference.Exists(cacheFile))
			{
				return await FileReference.ReadAllBytesAsync(cacheFile, cancellationToken);
			}
			FileReference missingFile = new FileReference(cacheFile.FullName + ".missing");
			if (FileReference.Exists(missingFile))
			{
				return null;
			}

			DirectoryReference.CreateDirectory(cacheFile.Directory);
			FileReference tempFile = new FileReference($"{cacheFile.FullName}.{Guid.NewGuid():N}.tmp");
			try
			{
				await Monitor.WriteFileAsync(relativePath, Target.Signature, tempFile, cancellationToken);
			}
			catch (LoreException ex) when (ex.ErrorCode == LoreSync.FileNotFoundErrorCode)
			{
				await FileReference.WriteAllTextAsync(missingFile, String.Empty, cancellationToken);
				return null;
			}
			byte[] data = await FileReference.ReadAllBytesAsync(tempFile, cancellationToken);
			try
			{
				FileReference.Move(tempFile, cacheFile, true);
			}
			catch (IOException)
			{
				FileUtils.ForceDeleteFile(tempFile);
			}
			return data;
		}
	}

	/// <summary>
	/// Outcome of a Lore transfer
	/// </summary>
	public sealed class LoreTransferResult
	{
		/// <summary>
		/// Result to report for the sync
		/// </summary>
		public WorkspaceUpdateResult Result { get; init; }

		/// <summary>
		/// Short code for how the transfer ended (eg. "success", "local_changes"), for telemetry; the same as the trace's "result"
		/// </summary>
		public string? Reason { get; init; }

		/// <summary>
		/// Explanation
		/// </summary>
		public string Message { get; init; } = String.Empty;

		/// <summary>
		/// Whether any file in the workspace may have changed. False when the transfer stopped before Lore wrote anything.
		/// </summary>
		public bool FilesChanged { get; init; }

		/// <summary>
		/// Files written
		/// </summary>
		public int Updated { get; init; }

		/// <summary>
		/// Files deleted
		/// </summary>
		public int Deleted { get; init; }

		/// <summary>
		/// Bytes written
		/// </summary>
		public long Bytes { get; init; }

		/// <summary>
		/// The Lore side of the workspace, for the steps after the transfer (set when the target revision was found)
		/// </summary>
		public LoreSession? Session { get; init; }

		/// <summary>
		/// Workspace-relative paths of the files open in Perforce that the sync changed and left with the user's edits, for Perforce's
		/// resolve (see <see cref="LorePerforceSync.ResolveKeptOpenFilesAsync"/>)
		/// </summary>
		public IReadOnlyList<string> KeptOpenPaths { get; init; } = Array.Empty<string>();

		/// <summary>
		/// Changelist the workspace was at before the transfer (the base of the kept files' edits)
		/// </summary>
		public int BaseChange { get; init; }

		/// <summary>
		/// Workspace-relative paths of files Perforce had written outside UGS that the transfer put back at the target revision, whose
		/// revision Perforce must be told (<see cref="LorePerforceSync.RecordPutBackFilesAsync"/>)
		/// </summary>
		public IReadOnlyList<string> PutBackPaths { get; init; } = Array.Empty<string>();

		/// <summary>
		/// Whether the sync failed because Lore has no valid login for the mirror (logging in, eg. with 'ugs lore-login', may fix it)
		/// </summary>
		public bool LoginRequired { get; init; }

		/// <summary>
		/// With the reason "needs_hop": the revision the sync should go to first (see <see cref="LoreSync.ShouldHop"/>), before anything changed
		/// </summary>
		public LoreIndexEntry? HopTo { get; init; }

		/// <summary>
		/// The changelist of the revision the sync went through first (see <see cref="LoreSync.ShouldHop"/>) and completed, when the sync to
		/// the target then failed: the files written on the way there are still to be recorded in Perforce's have table, at this changelist.
		/// 0 otherwise.
		/// </summary>
		public int HopChange { get; init; }
	}

	/// <summary>
	/// File transfer for workspaces in Lore mode (<see cref="WorkspaceBackend.Lore"/>): Lore writes the files that changed between the
	/// workspace's revision and the revision mirroring the target changelist. Perforce's have table stays as it was at takeover and is
	/// updated per file for open files only. The only Perforce commands a sync runs are for open files the sync changes: asking which files
	/// are open when Lore finds local changes, then handing the open ones to Perforce's resolve.
	/// </summary>
	public static class LoreSync
	{
		/// <summary>
		/// Lore error code for "file not found" (eg. from <c>file write</c>)
		/// </summary>
		public const int FileNotFoundErrorCode = 82;

		/// <summary>
		/// Threads used for attribute changes over a whole workspace
		/// </summary>
		const int ReadOnlyThreads = 16;

		/// <summary>
		/// Size of the record of files Lore changed since the takeover above which it's cut back to the files that really differ
		/// </summary>
		const int DriftedPruneThreshold = 20000;

		/// <summary>
		/// Most change journal records (bytes) a sync reads to find the files changed since the last sync; about 5 s at the 10 MB/s measured
		/// </summary>
		const long MaxChangeJournalBytes = 50L * 1024 * 1024;

		/// <summary>
		/// How many times a sync deals with the local changes Lore reports before writing anything, while each report names only new files
		/// </summary>
		const int MaxLocalChangeRounds = 4;

		/// <summary>
		/// Whether the record of files Lore changed is due to be cut back. The safety tests can set UGS_LORE_DRIFT_PRUNE to a lower threshold,
		/// which then applies without waiting for the record to triple.
		/// </summary>
		static bool ShouldPruneDrifted(LoreDriftedFiles drifted) => Int32.TryParse(Environment.GetEnvironmentVariable("UGS_LORE_DRIFT_PRUNE"), out int threshold) ? drifted.Count > threshold : drifted.ShouldPrune(DriftedPruneThreshold);

		/// <summary>
		/// Shared store for a workspace: from the settings, else LoreStore at the root of the workspace's drive on Windows, or in the
		/// user's local application data elsewhere (the filesystem root isn't writable there)
		/// </summary>
		public static DirectoryReference GetSharedStoreDir(DirectoryReference workspaceRoot, LoreWorkspaceSettings settings)
		{
			if (!String.IsNullOrEmpty(settings.SharedStore))
			{
				return new DirectoryReference(settings.SharedStore);
			}
			if (!OperatingSystem.IsWindows())
			{
				// DoNotVerify: without it .NET returns "" when the folder doesn't exist yet; EnsureSharedStoreAsync creates it
				string localAppData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData, Environment.SpecialFolderOption.DoNotVerify);
				return DirectoryReference.Combine(new DirectoryReference(localAppData), "UnrealGameSync", "LoreStore");
			}
			return new DirectoryReference(Path.Combine(Path.GetPathRoot(workspaceRoot.FullName) ?? workspaceRoot.FullName, "LoreStore"));
		}

		/// <summary>
		/// Folder-safe name for a repository URL
		/// </summary>
		public static string GetRepositoryKey(string remote) => new string(LoreAccess.GetRepositoryAddress(remote).Substring("lores://".Length).Select(x => Char.IsLetterOrDigit(x) || x == '.' || x == '-' ? x : '_').ToArray());

		/// <summary>
		/// Folder in the shared store holding the monitor instances, the changelist indexes and the caches
		/// </summary>
		public static DirectoryReference GetMonitorRoot(DirectoryReference storeDir) => DirectoryReference.Combine(storeDir, "monitor");

		/// <summary>
		/// The bare monitor instance for a repository
		/// </summary>
		public static DirectoryReference GetMonitorDir(DirectoryReference storeDir, LoreWorkspaceSettings settings) => DirectoryReference.Combine(GetMonitorRoot(storeDir), GetRepositoryKey(settings.Remote));

		/// <summary>
		/// Makes sure the shared store exists (Lore does not create one implicitly for a custom path)
		/// </summary>
		public static async Task EnsureSharedStoreAsync(LoreCli cli, DirectoryReference storeDir, string remote, CancellationToken cancellationToken)
		{
			DirectoryReference storeData = DirectoryReference.Combine(storeDir, LoreAccess.GetHost(remote), "shared_store");
			if (!DirectoryReference.Exists(storeData))
			{
				DirectoryReference.CreateDirectory(storeDir);
				LoreCommandResult result = await cli.ForInstance(null).RunAsync(new[] { "shared-store", "create", "lores://" + LoreAccess.GetHost(remote), "--path", storeDir.FullName, "--make-default", "false" }, null, cancellationToken);
				result.ThrowIfFailed();
			}
		}

		/// <summary>
		/// Opens (creating it if needed) the bare monitor instance and the changelist index for the workspace's mirror branch, refreshed to the branch's latest revision
		/// </summary>
		/// <param name="cli">Lore command line, not tied to an instance</param>
		/// <param name="storeDir">The shared store the monitor instance lives in</param>
		/// <param name="settings">The workspace's Lore settings (mirror and branch)</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="targetChange">Changelist about to be looked up: if the index is far behind, the refresh reads only down to it (see
		/// <see cref="LoreRevisionIndex.RefreshAsync(int?, CancellationToken)"/>)</param>
		public static async Task<LoreRevisionIndex> OpenIndexAsync(LoreCli cli, DirectoryReference storeDir, LoreWorkspaceSettings settings, ILogger logger, CancellationToken cancellationToken, int? targetChange = null)
		{
			DirectoryReference monitorDir = GetMonitorDir(storeDir, settings);
			if (!DirectoryReference.Exists(DirectoryReference.Combine(monitorDir, ".lore")))
			{
				await EnsureSharedStoreAsync(cli, storeDir, settings.Remote, cancellationToken);
				DirectoryReference.CreateDirectory(GetMonitorRoot(storeDir));
				await cli.CloneAsync(settings.Remote, monitorDir, null, null, settings.Branch, true, storeDir, null, cancellationToken);
			}

			LoreRevisionIndex index = CreateIndex(cli, storeDir, settings, logger);
			await index.LoadAsync(cancellationToken);
			using (PerfTraceScope trace = PerfTrace.Phase("lore_index_refresh"))
			{
				int added = await index.RefreshAsync(targetChange, cancellationToken);
				trace.Set("added", added);
				trace.Set("count", index.Count);
				trace.Set("gap", index.HasGap);
			}
			return index;
		}

		static LoreRevisionIndex CreateIndex(LoreCli cli, DirectoryReference storeDir, LoreWorkspaceSettings settings, ILogger logger)
		{
			FileReference indexFile = FileReference.Combine(GetMonitorRoot(storeDir), $"{GetRepositoryKey(settings.Remote)}-{settings.Branch}.index.json");
			return LoreRevisionIndex.Create(cli.ForInstance(GetMonitorDir(storeDir, settings)), settings.Branch, indexFile, logger);
		}

		/// <summary>
		/// The newest changelist the mirror has for a Lore mode workspace: refreshes the changelist index, reading only the latest revision
		/// if it's far behind (the rest is left for <see cref="FillIndexGapAsync"/>). Null if lore.exe isn't found.
		/// </summary>
		public static async Task<int?> GetNewestMirroredChangeAsync(DirectoryReference root, LoreWorkspaceSettings settings, ILogger logger, CancellationToken cancellationToken)
		{
			FileReference? executable = LoreCli.FindExecutable();
			if (executable == null)
			{
				return null;
			}
			LoreRevisionIndex index = await OpenIndexAsync(new LoreCli(executable, null, logger), GetSharedStoreDir(root, settings), settings, logger, cancellationToken, Int32.MaxValue);
			return index.Newest?.Change;
		}

		/// <summary>
		/// The newest changelist in the saved changelist index, without asking Lore; null if there's no index yet
		/// </summary>
		public static async Task<int?> ReadNewestIndexedChangeAsync(DirectoryReference root, LoreWorkspaceSettings settings, ILogger logger, CancellationToken cancellationToken)
		{
			FileReference? executable = LoreCli.FindExecutable();
			if (executable == null)
			{
				return null;
			}
			LoreRevisionIndex index = CreateIndex(new LoreCli(executable, null, logger), GetSharedStoreDir(root, settings), settings, logger);
			await index.LoadAsync(cancellationToken);
			return index.Newest?.Change;
		}

		/// <summary>
		/// Reads up to <paramref name="maxDepth"/> revisions of the gap a refresh left in the mirror's changelist index, saving as it goes.
		/// Returns whether a gap is left.
		/// </summary>
		public static async Task<bool> FillIndexGapAsync(DirectoryReference root, LoreWorkspaceSettings settings, int maxDepth, ILogger logger, CancellationToken cancellationToken)
		{
			FileReference? executable = LoreCli.FindExecutable();
			DirectoryReference storeDir = GetSharedStoreDir(root, settings);
			if (executable == null || !DirectoryReference.Exists(DirectoryReference.Combine(GetMonitorDir(storeDir, settings), ".lore")))
			{
				return false;
			}
			LoreRevisionIndex index = CreateIndex(new LoreCli(executable, null, logger), storeDir, settings, logger);
			await index.LoadAsync(cancellationToken);
			if (index.HasGap)
			{
				await index.FillGapAsync(null, maxDepth, cancellationToken);
			}
			return index.HasGap;
		}

		/// <summary>
		/// The changelist a mirrored revision is at: from the index, else from the revision's own metadata, eg. when the index
		/// doesn't reach back to it. Null if neither has it. Never 0, which Perforce's have table would take as "no revision" (#none).
		/// </summary>
		public static async Task<int?> GetChangeOfRevisionAsync(LoreCli monitor, LoreRevisionIndex index, string signature, CancellationToken cancellationToken)
		{
			LoreIndexEntry entry = index.Entries.FirstOrDefault(x => x.Signature == signature);
			if (entry.Signature != null && entry.Change > 0)
			{
				return entry.Change;
			}
			try
			{
				(LoreRevision revision, _) = await monitor.GetRevisionInfoAsync(signature, false, cancellationToken);
				return (revision.Changelist > 0) ? revision.Changelist : null;
			}
			catch (LoreException)
			{
				return null;
			}
		}

		/// <summary>
		/// Resolves a changelist to the revision that mirrors it (or the newest mirrored one below it), extending the index or reading its
		/// gap if needed. Returns null if the changelist is newer than the mirror or can't be found.
		/// </summary>
		public static async Task<LoreIndexEntry?> ResolveChangeAsync(LoreRevisionIndex index, int change, CancellationToken cancellationToken)
		{
			if (index.IsNewerThanMirror(change))
			{
				return null;
			}
			if (!index.TryGetAtOrBefore(change, out _) && !await index.FindByNumberAsync(change, cancellationToken))
			{
				if (index.IsInGap(change))
				{
					await index.FillGapAsync(change, 100000, cancellationToken);
				}
				else
				{
					await index.ExtendAsync(change, 100000, cancellationToken);
				}
			}
			return index.TryGetAtOrBefore(change, out LoreIndexEntry entry) ? entry : null;
		}

		/// <summary>
		/// The view for a workspace's sync paths and filter (Build.version is rewritten locally by every sync, so Lore must not manage it)
		/// </summary>
		public static List<string> BuildView(IReadOnlyList<string> relativeSyncPaths, IEnumerable<string> syncFilter, WorkspaceUpdateOptions options)
		{
			List<string> excludes = new List<string> { WorkspaceUpdate.BuildVersionFileName };
			if (options.HasFlag(WorkspaceUpdateOptions.ContentOnly))
			{
				excludes.Add("*.usf");
				excludes.Add("*.ush");
			}
			return LoreViewBuilder.Build(relativeSyncPaths, syncFilter, excludes);
		}

		/// <summary>
		/// The view file of a workspace's instance
		/// </summary>
		public static FileReference GetViewFile(DirectoryReference workspaceRoot) => FileReference.Combine(workspaceRoot, ".lore", "view");

		/// <summary>
		/// Whether the workspace's instance has the given view
		/// </summary>
		public static bool ViewMatches(DirectoryReference workspaceRoot, List<string> view)
		{
			FileReference viewFile = GetViewFile(workspaceRoot);
			if (!FileReference.Exists(viewFile))
			{
				return false;
			}
			string[] current = FileReference.ReadAllLines(viewFile).Select(x => x.TrimEnd()).Where(x => x.Length > 0).ToArray();
			return current.SequenceEqual(view.Select(x => x.TrimEnd()).Where(x => x.Length > 0));
		}

		/// <summary>
		/// The folder a view line applies to: its literal part before any wildcard. Null for lines that can match at any depth.
		/// </summary>
		public static string? GetViewLinePrefix(string line)
		{
			string pattern = line.Trim().TrimStart('!');
			if (!pattern.StartsWith('/'))
			{
				return null;
			}
			List<string> literal = new List<string>();
			foreach (string segment in pattern.Trim('/').Split('/'))
			{
				if (segment.IndexOfAny(new[] { '*', '?', '[', '\\' }) >= 0)
				{
					break;
				}
				literal.Add(segment);
			}
			return String.Join("/", literal);
		}

		/// <summary>
		/// Folders a view change could affect, or null if it could affect anything (a changed line that matches at any depth, or a
		/// reordering that changes which kind of rule wins)
		/// </summary>
		public static List<string>? GetAffectedFolders(IReadOnlyList<string> currentView, IReadOnlyList<string> newView)
		{
			List<string> current = currentView.Select(x => x.TrimEnd()).Where(x => x.Length > 0).ToList();
			List<string> next = newView.Select(x => x.TrimEnd()).Where(x => x.Length > 0).ToList();
			List<string> changed = current.Except(next, StringComparer.Ordinal).Concat(next.Except(current, StringComparer.Ordinal)).ToList();

			// Outside the changed lines' folders the lines in both views decide, the last match winning; reordering lines within a run of one
			// kind (exclusions, or inclusions) keeps the last match of that kind, eg. a project config moving paths between sync categories
			HashSet<string> changedSet = new HashSet<string>(changed, StringComparer.Ordinal);
			if (!GetViewRuns(current.Where(x => !changedSet.Contains(x))).SequenceEqual(GetViewRuns(next.Where(x => !changedSet.Contains(x))), StringComparer.Ordinal))
			{
				return null;
			}
			List<string> folders = new List<string>();
			foreach (string line in changed)
			{
				string? prefix = GetViewLinePrefix(line);
				if (String.IsNullOrEmpty(prefix))
				{
					return null;
				}
				folders.Add(prefix);
			}
			return folders.Distinct(StringComparer.OrdinalIgnoreCase).ToList();
		}

		/// <summary>
		/// A view's runs of consecutive lines of one kind (inclusions start with '!'), each as its sorted lines
		/// </summary>
		static List<string> GetViewRuns(IEnumerable<string> lines)
		{
			List<string> runs = new List<string>();
			List<string> run = new List<string>();
			bool? include = null;
			foreach (string line in lines)
			{
				bool lineInclude = line.StartsWith('!');
				if (include != null && lineInclude != include)
				{
					runs.Add(String.Join("\n", run.Distinct(StringComparer.Ordinal).OrderBy(x => x, StringComparer.Ordinal)));
					run.Clear();
				}
				include = lineInclude;
				run.Add(line);
			}
			if (run.Count > 0)
			{
				runs.Add(String.Join("\n", run.Distinct(StringComparer.Ordinal).OrderBy(x => x, StringComparer.Ordinal)));
			}
			return runs;
		}

		/// <summary>
		/// Applies a sync filter change as Perforce mode's sync does. Files the new view leaves out are removed, except open ones and writable
		/// ones (which may be edits; Perforce's sync doesn't remove writable files either), and files that aren't the depot's (eg. build
		/// outputs) are left alone. Files it brings in are written at the workspace's revision, and the sync then takes them to the target,
		/// except ones already on disk that are writable and differ (kept as edits). Files of the changed folders that were already in the view
		/// keep what they have (edits, Perforce's writes, deletions), though Lore writes the whole folder. Perforce's have table is told about both
		/// (<see cref="LoreHavePending"/>, recorded before the files change). The change itself is recorded before anything changes and until
		/// it's done, so the next sync completes one that was interrupted. Returns null if the change was applied, otherwise why not.
		/// </summary>
		static async Task<string?> ApplyViewChangeAsync(LoreSession session, ProjectInfo project, DirectoryReference root, List<string> view, string currentRevision, LoreViewChange? interrupted, bool allWrite, Func<CancellationToken, Task<HashSet<string>?>> getOpenedPaths, Func<IReadOnlyList<string>, CancellationToken, Task<HashSet<string>?>>? getAlwaysWritablePaths, ILogger logger, CancellationToken cancellationToken)
		{
			using PerfTraceScope trace = PerfTrace.Phase("lore_view_change", ("interrupted", interrupted != null));

			// Perforce is told the files the change adds and removes at the workspace's changelist, so it has to be known (0 would be #none)
			int? workspaceChange = await GetChangeOfRevisionAsync(session.Monitor, session.Index, currentRevision, cancellationToken);
			if (workspaceChange == null)
			{
				return $"Couldn't find which changelist the workspace's Lore revision ({currentRevision}) mirrors, so the sync filter change wasn't applied; nothing was changed. Try the sync again; if it keeps failing, run 'ugs lore-check'.";
			}
			int currentChange = workspaceChange.Value;
			FileReference viewFile = GetViewFile(root);
			List<string> currentView = FileReference.Exists(viewFile) ? (await FileReference.ReadAllLinesAsync(viewFile, CancellationToken.None)).ToList() : new List<string>();

			// The views the workspace had all its files from before the change began, and the ones an interrupted change was going to, which
			// may have left files on disk
			List<List<string>> previousViews = interrupted?.PreviousViews ?? new List<List<string>> { currentView };
			List<List<string>> intermediateViews = new List<List<string>>();
			foreach (List<string> intermediateView in (interrupted?.IntermediateViews ?? new List<List<string>>()).Append(interrupted?.NewView ?? currentView).Append(currentView))
			{
				if (!intermediateView.SequenceEqual(view) && !previousViews.Concat(intermediateViews).Any(x => x.SequenceEqual(intermediateView)))
				{
					intermediateViews.Add(intermediateView);
				}
			}

			// The folders whose files the change can add or remove: what the changed lines name
			List<string> folders = new List<string>();
			foreach (List<string> previousView in previousViews.Concat(intermediateViews))
			{
				List<string>? affected = GetAffectedFolders(previousView, view);
				if (affected == null)
				{
					return "The sync filter changed in a way that can change which files the workspace has anywhere (a line that matches at any depth, or lines in another order), and Lore mode can't apply that. Change the filter back, or switch the workspace to Perforce ('ugs backend perforce') to apply it.";
				}
				folders.AddRange(affected);
			}
			folders = folders.Distinct(StringComparer.OrdinalIgnoreCase).ToList();
			trace.Set("folders", folders.Count);
			new LoreViewChange { PreviousViews = previousViews, IntermediateViews = intermediateViews, NewView = view }.Save(project.DataFolder);

			List<LoreViewMatcher> previousMatchers = previousViews.Select(x => new LoreViewMatcher(x)).ToList();
			List<LoreViewMatcher> intermediateMatchers = intermediateViews.Select(x => new LoreViewMatcher(x)).ToList();
			LoreViewMatcher newMatcher = new LoreViewMatcher(view);
			bool WasIncluded(string path) => previousMatchers.Any(x => x.Matches(path));
			bool MayBeOnDisk(string path) => WasIncluded(path) || intermediateMatchers.Any(x => x.Matches(path));
			bool IsEntering(string path) => newMatcher.Matches(path) && !WasIncluded(path);
			LoreHavePending pending = LoreHavePending.Load(project.DataFolder);

			// Edits an interrupted change copied aside go back first
			DirectoryReference keptDir = LoreViewChange.GetKeptDir(project.DataFolder);
			if (interrupted != null)
			{
				RestoreViewChangeFiles(root, keptDir, interrupted.KeptFiles, interrupted.ReadOnlyFiles, interrupted.DeletedFiles);
			}

			// Files the new view leaves out
			List<string> onDisk = folders.Where(x => DirectoryReference.Exists(DirectoryReference.Combine(root, x)) || FileReference.Exists(FileReference.Combine(root, x))).ToList();
			List<string> leaving = EnumerateFiles(root, onDisk).Where(x => MayBeOnDisk(x) && !newMatcher.Matches(x)).ToList();
			List<string> removed = new List<string>();
			List<string> keptLeaving = new List<string>();
			if (leaving.Count > 0)
			{
				List<LoreStatusEntry> scan = await session.Workspace.ScanAsync(onDisk, cancellationToken);
				HashSet<string> untracked = new HashSet<string>(scan.Where(x => x.IsFile && x.Action == LoreStatusEntry.Untracked).Select(x => x.Path), StringComparer.OrdinalIgnoreCase);
				HashSet<string> modified = new HashSet<string>(scan.Where(x => x.IsFile && x.Action == LoreStatusEntry.Modified).Select(x => x.Path), StringComparer.OrdinalIgnoreCase);
				modified.ExceptWith(LoreLineEndings.GetUnchangedCrlfBatchFiles(root, modified));
				HashSet<string>? opened = await getOpenedPaths(cancellationToken);
				// Files of types Perforce keeps writable (+w) aren't edits either: Perforce's sync removes them
				List<string> tracked = leaving.Where(x => !untracked.Contains(x)).ToList();
				List<string> writable = allWrite ? new List<string>() : tracked.Where(x => !IsReadOnly(FileReference.Combine(root, x))).ToList();
				HashSet<string> alwaysWritable = (writable.Count > 0 && getAlwaysWritablePaths != null) ? (await getAlwaysWritablePaths(writable, cancellationToken) ?? new HashSet<string>()) : new HashSet<string>();
				foreach (string path in tracked)
				{
					bool unedited = allWrite ? !modified.Contains(path) : (IsReadOnly(FileReference.Combine(root, path)) || alwaysWritable.Contains(path));
					(opened != null && !opened.Contains(path) && unedited ? removed : keptLeaving).Add(path);
				}
				if (removed.Count > 0)
				{
					foreach (string path in removed)
					{
						pending.Changes[path] = 0;
					}
					pending.Save(project.DataFolder);
					foreach (string path in removed)
					{
						FileUtils.ForceDeleteFile(FileReference.Combine(root, path));
					}
				}
			}
			FaultPoint("view_change_removed");

			// The new view, then the files it brings in: missing from the disk, or read-only with other content (Perforce's)
			await FileReference.WriteAllTextAsync(viewFile, LoreViewBuilder.Format(view), cancellationToken);
			List<string> added = new List<string>();
			List<string> keptEntering = new List<string>();
			HashSet<string> inRevision = await session.Monitor.GetExistingPathsAsync(folders, currentRevision, cancellationToken);
			foreach (string folder in folders.Where(x => inRevision.Contains(x)))
			{
				// Lore writes the folder (a scan wouldn't report its files as missing: they were outside the view). Files of it already on disk
				// are Perforce's when read-only or of a type Perforce keeps writable (+w), and replaced; other writable ones may be edits, so
				// they're copied aside first and put back if they differ from the revision.
				List<string> existing = EnumerateFiles(root, new[] { folder }).Where(IsEntering).ToList();
				List<string> writableExisting = existing.Where(x => allWrite || !IsReadOnly(FileReference.Combine(root, x))).ToList();
				HashSet<string> writableByType = (!allWrite && writableExisting.Count > 0 && getAlwaysWritablePaths != null) ? (await getAlwaysWritablePaths(writableExisting, cancellationToken) ?? new HashSet<string>()) : new HashSet<string>();
				List<string> copies = writableExisting.Where(x => !writableByType.Contains(x)).ToList();

				// The reset writes the whole folder, including files that were already in the view: those keep exactly what they have, as
				// a filter change in Perforce mode doesn't touch them. Lore's scan says which differ from the revision (an edit, or what P4V
				// wrote, whatever the attribute) and which are missing (deleted, or open for delete), which the reset would bring back.
				List<LoreStatusEntry> before = await session.Workspace.ScanAsync(new[] { folder }, cancellationToken);
				List<string> changedInView = before.Where(x => x.IsFile && x.Action == LoreStatusEntry.Modified && !IsEntering(x.Path)).Select(x => x.Path).ToList();
				// Batch files UGS put back to CRLF (LoreLineEndings): reset with the others, and put back to CRLF below
				HashSet<string> crlfInView = LoreLineEndings.GetUnchangedCrlfBatchFiles(root, changedInView);
				changedInView.RemoveAll(crlfInView.Contains);
				List<string> missingInView = before.Where(x => x.IsFile && x.Action == LoreStatusEntry.Missing && !IsEntering(x.Path)).Select(x => x.Path).ToList();
				List<string> readOnlyInView = changedInView.Where(x => IsReadOnly(FileReference.Combine(root, x))).ToList();
				copies.AddRange(changedInView.Where(x => !copies.Contains(x, StringComparer.OrdinalIgnoreCase)));
				if (copies.Count > 0 || missingInView.Count > 0)
				{
					foreach (string path in copies)
					{
						FileReference copy = FileReference.Combine(keptDir, path);
						DirectoryReference.CreateDirectory(copy.Directory);
						FileReference.Copy(FileReference.Combine(root, path), copy, true);
					}
					new LoreViewChange { PreviousViews = previousViews, IntermediateViews = intermediateViews, NewView = view, KeptFiles = copies, ReadOnlyFiles = readOnlyInView, DeletedFiles = missingInView }.Save(project.DataFolder);
				}
				foreach (string path in existing.Concat(readOnlyInView).Where(x => !allWrite && IsReadOnly(FileReference.Combine(root, x))))
				{
					SetReadOnly(FileReference.Combine(root, path), false);
				}
				await session.Workspace.ResetAsync(new[] { folder }, null, false, cancellationToken);
				FaultPoint("view_change_reset");
				if (copies.Count > 0 || missingInView.Count > 0)
				{
					keptEntering.AddRange(RestoreViewChangeFiles(root, keptDir, copies, readOnlyInView, missingInView).Where(IsEntering));
					new LoreViewChange { PreviousViews = previousViews, IntermediateViews = intermediateViews, NewView = view }.Save(project.DataFolder);
				}
				if (changedInView.Count > 0 || missingInView.Count > 0)
				{
					logger.LogInformation("Lore: {Count} files the filter already had under {Folder} were left as they were (edited, changed by Perforce or deleted): {Files}", changedInView.Count + missingInView.Count, folder, LoreCheck.Summarize(changedInView.Concat(missingInView)));
				}
				FaultPoint("view_change_added");

				// Everything of the depot's the view brought in is now on disk at the workspace's revision, apart from the edits kept
				List<LoreStatusEntry> after = await session.Workspace.ScanAsync(new[] { folder }, cancellationToken);
				HashSet<string> notAtRevision = new HashSet<string>(after.Where(x => x.IsFile).Select(x => x.Path), StringComparer.OrdinalIgnoreCase);
				List<string> entering = EnumerateFiles(root, new[] { folder }).Where(x => IsEntering(x) && !notAtRevision.Contains(x)).ToList();
				HashSet<string> enteringAlwaysWritable = (!allWrite && entering.Count > 0 && getAlwaysWritablePaths != null) ? (await getAlwaysWritablePaths(entering, cancellationToken) ?? new HashSet<string>()) : new HashSet<string>();
				foreach (string path in entering)
				{
					if (!allWrite && !enteringAlwaysWritable.Contains(path))
					{
						SetReadOnly(FileReference.Combine(root, path), true);
					}
					pending.Changes[path] = currentChange;
					added.Add(path);
				}
				LoreLineEndings.ConvertBatchFilesToCrlf(root, entering.Concat(crlfInView.Where(x => !notAtRevision.Contains(x))), logger, cancellationToken);
				pending.Save(project.DataFolder);
			}
			LoreViewChange.Delete(project.DataFolder);

			trace.Set("added", added.Count);
			trace.Set("removed", removed.Count);
			trace.Set("kept", keptLeaving.Count + keptEntering.Count);
			logger.LogInformation("Lore: the sync filter changed ({Folders}): {Added} files added at the workspace's revision, {Removed} removed.", String.Join(", ", folders.Take(5)) + ((folders.Count > 5) ? ", ..." : ""), added.Count, removed.Count);
			if (keptLeaving.Count > 0)
			{
				logger.LogWarning("Lore: {Count} files the filter now leaves out are open in Perforce or writable (maybe edited), so they're left in place, as Perforce mode leaves them: {Files}", keptLeaving.Count, LoreCheck.Summarize(keptLeaving));
			}
			if (keptEntering.Count > 0)
			{
				logger.LogWarning("Lore: {Count} files the filter now brings in were already on disk, writable and different from the workspace's revision, so they're left as they are: {Files}", keptEntering.Count, LoreCheck.Summarize(keptEntering));
			}
			return null;
		}

		/// <summary>
		/// Whether two files have the same content
		/// </summary>
		static bool FilesEqual(FileReference first, FileReference second)
		{
			using FileStream firstStream = FileReference.Open(first, FileMode.Open, FileAccess.Read, FileShare.Read);
			using FileStream secondStream = FileReference.Open(second, FileMode.Open, FileAccess.Read, FileShare.Read);
			if (firstStream.Length != secondStream.Length)
			{
				return false;
			}
			byte[] firstBuffer = new byte[65536];
			byte[] secondBuffer = new byte[65536];
			for (; ; )
			{
				int firstRead = firstStream.ReadAtLeast(firstBuffer, firstBuffer.Length, false);
				int secondRead = secondStream.ReadAtLeast(secondBuffer, secondBuffer.Length, false);
				if (firstRead != secondRead || !firstBuffer.AsSpan(0, firstRead).SequenceEqual(secondBuffer.AsSpan(0, secondRead)))
				{
					return false;
				}
				if (firstRead == 0)
				{
					return true;
				}
			}
		}

		/// <summary>
		/// Puts the files a filter change preserved back as they were before Lore wrote their folder: the copies (read-only again where they
		/// were), and the files that were missing deleted again. Returns the copies put back (see <see cref="PutBackViewChangeCopies"/>).
		/// </summary>
		static List<string> RestoreViewChangeFiles(DirectoryReference root, DirectoryReference keptDir, IEnumerable<string> keptFiles, IEnumerable<string> readOnlyFiles, IEnumerable<string> deletedFiles)
		{
			List<string> kept = PutBackViewChangeCopies(root, keptDir, keptFiles);
			foreach (string path in readOnlyFiles)
			{
				SetReadOnly(FileReference.Combine(root, path), true);
			}
			foreach (string path in deletedFiles)
			{
				FileUtils.ForceDeleteFile(FileReference.Combine(root, path));
			}
			return kept;
		}

		/// <summary>
		/// Puts back files a filter change copied aside before Lore wrote their folder, and deletes the copies. Returns the ones that differ
		/// from what Lore wrote (edits kept); the others are left as Lore wrote them.
		/// </summary>
		static List<string> PutBackViewChangeCopies(DirectoryReference root, DirectoryReference keptDir, IEnumerable<string> paths)
		{
			List<string> kept = new List<string>();
			foreach (string path in paths)
			{
				FileReference copy = FileReference.Combine(keptDir, path);
				FileReference file = FileReference.Combine(root, path);
				if (!FileReference.Exists(copy))
				{
					continue;
				}
				if (!FileReference.Exists(file) || !FilesEqual(copy, file))
				{
					if (FileReference.Exists(file))
					{
						SetReadOnly(file, false);
					}
					DirectoryReference.CreateDirectory(file.Directory);
					FileReference.Copy(copy, file, true);
					kept.Add(path);
				}
			}
			if (DirectoryReference.Exists(keptDir))
			{
				FileUtils.ForceDeleteDirectory(keptDir);
			}
			return kept;
		}

		/// <summary>
		/// Workspace-relative paths of the files on disk at or under the given workspace-relative paths (files or folders), skipping the
		/// Lore instance's and UGS's own folders
		/// </summary>
		static IEnumerable<string> EnumerateFiles(DirectoryReference root, IEnumerable<string> paths)
		{
			HashSet<string> seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (string path in paths)
			{
				FileReference file = FileReference.Combine(root, path);
				DirectoryReference dir = DirectoryReference.Combine(root, path);
				IEnumerable<string> found = FileReference.Exists(file) ? new[] { path } : DirectoryReference.Exists(dir) ? Directory.EnumerateFiles(dir.FullName, "*", SearchOption.AllDirectories).Select(x => new FileReference(x).MakeRelativeTo(root).Replace('\\', '/')) : Enumerable.Empty<string>();
				foreach (string relativePath in found)
				{
					if (!relativePath.StartsWith(".lore/", StringComparison.OrdinalIgnoreCase) && !relativePath.StartsWith(".ugs/", StringComparison.OrdinalIgnoreCase) && seen.Add(relativePath))
					{
						yield return relativePath;
					}
				}
			}
		}

		/// <summary>
		/// Once per workspace taken over by a build from before batch files were converted to CRLF: its batch files with the revision's
		/// content (as Lore confirms, so not ones Perforce wrote at another revision) are converted. Lists the view's files on disk once.
		/// </summary>
		static async Task ConvertBatchFilesOnceAsync(LoreCli workspace, DirectoryReference root, string revision, ILogger logger, CancellationToken cancellationToken)
		{
			if (LoreLineEndings.AllBatchFilesConverted(root))
			{
				return;
			}
			FileReference viewFile = GetViewFile(root);
			if (!FileReference.Exists(viewFile))
			{
				return;
			}
			using PerfTraceScope trace = PerfTrace.Phase("lore_batch_files_once");
			try
			{
				string[] view = await FileReference.ReadAllLinesAsync(viewFile, cancellationToken);
				LoreViewMatcher matcher = new LoreViewMatcher(view);
				List<string> batchFiles = EnumerateFiles(root, LoreCheck.GetScanPaths(root, view) ?? new List<string> { "" }).Where(x => LoreLineEndings.IsBatchFile(x) && matcher.Matches(x)).ToList();

				// CRLF ones without a record (kept by an earlier takeover, or the record was lost) are compared as LF, then go back to CRLF
				HashSet<string> recorded = LoreLineEndings.GetUnchangedCrlfBatchFiles(root, batchFiles);
				List<string> asLf = LoreLineEndings.ConvertFiles(batchFiles.Where(x => !recorded.Contains(x)).Select(x => FileReference.Combine(root, x).FullName).ToList(), LoreLineEndings.TryConvertCrlfToLf, "Comparing batch files with CRLF line endings", null, logger, cancellationToken, ProjectInfo.GetDataFolder(root));
				HashSet<string> unmodified = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
				try
				{
					foreach (IReadOnlyList<string> batch in LorePerforceSync.SplitIntoBatches(batchFiles.Where(x => !recorded.Contains(x)).ToList(), LoreCheck.BatchSize))
					{
						unmodified.UnionWith(await workspace.GetUnmodifiedPathsAsync(batch, revision, cancellationToken));
					}
				}
				finally
				{
					LoreLineEndings.ConvertFiles(asLf.Where(x => !unmodified.Contains(new FileReference(x).MakeRelativeTo(root).Replace('\\', '/'))).ToList(), LoreLineEndings.TryConvertLfToCrlf, "Converting batch files back to CRLF line endings", null, logger, CancellationToken.None, ProjectInfo.GetDataFolder(root));
				}
				int converted = LoreLineEndings.ConvertBatchFilesToCrlf(root, batchFiles.Where(unmodified.Contains), logger, cancellationToken);
				trace.Set("batch_files", batchFiles.Count);
				trace.Set("converted", converted);
				logger.LogInformation("Lore: converted {Count} of the workspace's {Total} batch files to CRLF line endings (once).", converted, batchFiles.Count);
				LoreLineEndings.NoteAllBatchFilesConverted(root);
			}
			catch (Exception ex) when (ex is LoreException or IOException or UnauthorizedAccessException)
			{
				logger.LogWarning("Lore: couldn't convert the workspace's batch files to CRLF line endings ({Message}); the next sync tries again.", ex.Message);
			}
		}

		/// <summary>
		/// Opens a session for a Lore mode workspace at the revision its instance is at, for commands that work on the workspace outside a
		/// sync (eg. checking it). Refreshes the mirror's changelist index.
		/// </summary>
		public static async Task<LoreSession> OpenSessionAsync(LoreCli cli, DirectoryReference root, LoreWorkspaceSettings settings, ILogger logger, CancellationToken cancellationToken)
		{
			LoreCli workspace = cli.ForInstance(root);
			DirectoryReference storeDir = GetSharedStoreDir(root, settings);
			LoreRevisionIndex index = await OpenIndexAsync(cli, storeDir, settings, logger, cancellationToken);
			LoreInstanceState state = await workspace.GetStateAsync(cancellationToken);
			LoreCli monitor = cli.ForInstance(GetMonitorDir(storeDir, settings));
			LoreIndexEntry target = index.Entries.FirstOrDefault(x => x.Signature == state.Revision);
			if (target.Signature == null)
			{
				// Not in the index: the revision's own metadata says its changelist; 0 if that doesn't either (callers that tell Perforce a
				// revision skip it then)
				target = new LoreIndexEntry(await GetChangeOfRevisionAsync(monitor, index, state.Revision, cancellationToken) ?? 0, state.Revision, state.RevisionNumber);
			}
			return new LoreSession(settings, workspace, monitor, index, target, storeDir);
		}

		/// <summary>
		/// Version files UGS rewrites after each sync in the older versioning modes. Perforce's clobber check doesn't ask about them, and
		/// neither does this one.
		/// </summary>
		static bool IsRewrittenVersionFile(string relativePath) => ("/" + relativePath).Equals(WorkspaceUpdate.VersionHeaderFileName, StringComparison.OrdinalIgnoreCase) || ("/" + relativePath).Equals(WorkspaceUpdate.ObjectVersionFileName, StringComparison.OrdinalIgnoreCase);

		/// <summary>
		/// Transfers the files for a sync to <c>context.ChangeNumber</c> through Lore
		/// </summary>
		/// <param name="context">Update context</param>
		/// <param name="project">Project being synced</param>
		/// <param name="relativeSyncPaths">Sync paths, as computed by WorkspaceUpdate.GetRelativeSyncPaths</param>
		/// <param name="progress">Progress to update</param>
		/// <param name="beforeWrite">Called once, just before the first file in the workspace changes</param>
		/// <param name="getOpenedPaths">Returns the workspace-relative paths of the files open in Perforce, or null if Perforce couldn't be asked.
		/// Only called when Lore finds locally modified files in the way of the sync: open files are never overwritten.</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="hasNewerInPerforce">Whether Perforce has newer revisions of the given files than the workspace's, for the workspace check; null if it can't say</param>
		/// <param name="getAlwaysWritablePaths">Of the given files, the ones Perforce types as always writable (+w); null if it can't say</param>
		/// <param name="recordInPerforce">Records the given files in Perforce's have table at a changelist; false if that failed</param>
		/// <param name="getHaveChange">The newest changelist Perforce has the workspace's files at, or null if it can't say. Only called when Lore
		/// refuses the sync for local changes: the workspace's files may then be at a different changelist than Lore's revision (Perforce wrote
		/// them outside UGS), and going to that changelist first leaves only the files that differ from it for the rest of the sync.</param>
		public static async Task<LoreTransferResult> TransferAsync(WorkspaceUpdateContext context, ProjectInfo project, IReadOnlyList<string> relativeSyncPaths, ProgressValue progress, Action beforeWrite, Func<CancellationToken, Task<HashSet<string>?>> getOpenedPaths, ILogger logger, CancellationToken cancellationToken, Func<IReadOnlyList<string>, CancellationToken, Task<bool?>>? hasNewerInPerforce = null, Func<IReadOnlyList<string>, CancellationToken, Task<HashSet<string>?>>? getAlwaysWritablePaths = null, Func<IReadOnlyList<string>, int, CancellationToken, Task<bool>>? recordInPerforce = null, Func<CancellationToken, Task<int?>>? getHaveChange = null)
		{
			using PerfTraceScope trace = PerfTrace.Phase("lore_transfer", ("change", context.ChangeNumber));

			LoreWorkspaceSettings settings = context.UserWorkspaceSettings?.Lore ?? new LoreWorkspaceSettings();
			DirectoryReference root = project.LocalRootPath;

			FileReference? executable = LoreCli.FindExecutable();
			if (executable == null)
			{
				return Fail(trace, "no_lore", $"lore.exe was not found (set {LoreCli.ExecutableEnvVarName} or add it to the PATH). To sync through Perforce instead, run 'ugs backend perforce'.");
			}
			if (!DirectoryReference.Exists(DirectoryReference.Combine(root, ".lore")))
			{
				return Fail(trace, "no_instance", $"{root} is in Lore mode but has no Lore instance. Run 'ugs backend lore' to let Lore take it over, or 'ugs backend perforce' to sync through Perforce.");
			}
			if (context.Options.HasFlag(WorkspaceUpdateOptions.SyncSingleChange))
			{
				return Fail(trace, "single_change", "Syncing a single changelist isn't supported in Lore mode yet. Run 'ugs backend perforce' to do it through Perforce.");
			}

			// The view must describe the same files as the sync filter (checked against the revisions once they're known)
			List<string> view = BuildView(relativeSyncPaths, context.SyncFilter, context.Options);

			LoreCli cli = new LoreCli(executable, null, logger);
			LoreCli workspace = cli.ForInstance(root);
			DirectoryReference storeDir = GetSharedStoreDir(root, settings);

			// Target revision. Problems with the login or permissions show up here, as the index refresh is the first remote call.
			progress.Set("Checking Lore mirror...", 0.0f);
			LoreRevisionIndex index;
			LoreIndexEntry? target;
			try
			{
				index = await OpenIndexAsync(cli, storeDir, settings, logger, cancellationToken, context.ChangeNumber);
				target = await ResolveChangeAsync(index, context.ChangeNumber, cancellationToken);
			}
			catch (LoreException ex)
			{
				LoreTransferResult failed = Fail(trace, "index_failed", LoreAccess.DescribeFailure(ex, settings.Remote) ?? $"Unable to read the Lore mirror's history: {ex.Message}");
				return LoreAccess.IsLoginFailure(ex) ? new LoreTransferResult { Result = failed.Result, Reason = "login_required", Message = failed.Message, LoginRequired = true } : failed;
			}
			if (target == null)
			{
				string reason = index.IsNewerThanMirror(context.ChangeNumber) ? $"CL {context.ChangeNumber} isn't in the Lore mirror yet (the mirror is at CL {index.Newest?.Change}). Sync to that changelist, or wait for the mirror to catch up." : $"No mirrored revision was found for CL {context.ChangeNumber}.";
				return Fail(trace, "not_mirrored", reason);
			}
			trace.Set("target_revision", target.Value.Number);
			trace.Set("target_mirrored_change", target.Value.Change);
			if (target.Value.Change != context.ChangeNumber)
			{
				logger.LogInformation("CL {Change} has no mirrored revision of its own; using revision {Number}, which mirrors CL {Mirrored}.", context.ChangeNumber, target.Value.Number, target.Value.Change);
			}
			LoreSession session = new LoreSession(settings, workspace, cli.ForInstance(GetMonitorDir(storeDir, settings)), index, target.Value, storeDir);

			// After a Lore stream switch the Perforce client is still on its own stream: a file checked out now opens that stream's file while
			// the disk has the other stream's content, and a submit would put that content into the client's stream. Asked while it lasts.
			if (settings.IsOnOtherStreamThanClient)
			{
				HashSet<string>? openedOnClientStream = await getOpenedPaths(cancellationToken);
				if (openedOnClientStream != null && openedOnClientStream.Count > 0)
				{
					trace.Set("open_on_client_stream", openedOnClientStream.Count);
					logger.LogWarning("Lore: {Count} files are checked out in Perforce on {ClientStream}, but the workspace has {Stream}'s files (eg. {File}). Don't submit them from this workspace: that would put {Stream}'s content into {ClientStream}. Revert them ('p4 revert -k' keeps your local changes).", openedOnClientStream.Count, settings.ClientStream, settings.Stream, openedOnClientStream.First(), settings.Stream, settings.ClientStream);
				}
			}

			// UGS's own config files follow the mirror's latest revision (Perforce mode reads them from the depot at head). They're kept in
			// a separate instance, so this runs alongside the transfer.
			Task configUpdate = UpdateConfigFilesAsync(cli, storeDir, settings, project, index, logger, cancellationToken);
			try
			{
				// The first refusal for local changes may send the sync through the changelist Perforce has the files at (see ShouldHop)
				bool beforeWriteCalled = false;
				Action beforeWriteOnce = () =>
				{
					if (!beforeWriteCalled)
					{
						beforeWriteCalled = true;
						beforeWrite();
					}
				};
				Func<long, LoreIndexEntry, CancellationToken, Task<LoreIndexEntry?>>? findHopTarget = (getHaveChange == null || settings.IsOnOtherStreamThanClient) ? null : (instanceNumber, finalTarget, ct) => FindHopTargetAsync(index, getHaveChange, instanceNumber, finalTarget, logger, ct);
				LoreTransferResult result = await TransferFilesAsync(context, project, root, settings, workspace, session, view, progress, beforeWriteOnce, getOpenedPaths, hasNewerInPerforce, getAlwaysWritablePaths, recordInPerforce, trace, logger, cancellationToken, findHopTarget);
				if (result.Reason != "needs_hop" || result.HopTo == null)
				{
					return result;
				}

				LoreIndexEntry hop = result.HopTo.Value;
				logger.LogInformation("Lore: the workspace's files are at CL {Change} in Perforce, not at Lore's revision; syncing to revision {Number} (CL {Mirrored}) first, then to the target.", hop.Change, hop.Number, hop.Change);
				trace.Set("hop_revision", hop.Number);
				progress.Set($"Syncing to CL {hop.Change} first...", 0.0f);
				LoreSession hopSession = new LoreSession(settings, workspace, cli.ForInstance(GetMonitorDir(storeDir, settings)), index, hop, storeDir);
				LoreTransferResult hopResult = await TransferFilesAsync(context, project, root, settings, workspace, hopSession, view, progress, beforeWriteOnce, getOpenedPaths, hasNewerInPerforce, getAlwaysWritablePaths, recordInPerforce, trace, logger, cancellationToken, null);
				if (hopResult.Result != WorkspaceUpdateResult.Success)
				{
					return hopResult;
				}
				LoreTransferResult final = await TransferFilesAsync(context, project, root, settings, workspace, session, view, progress, beforeWriteOnce, getOpenedPaths, hasNewerInPerforce, getAlwaysWritablePaths, recordInPerforce, trace, logger, cancellationToken, null);
				// The records of what the hop wrote are made if the final leg then failed, except after conflicts: Lore wrote the target's revision
				// then, and the next sync settles the records of that
				int hopChange = (final.Result == WorkspaceUpdateResult.Success || final.Reason == "sync_conflicts") ? 0 : hop.Change;
				return new LoreTransferResult
				{
					Result = final.Result,
					Reason = final.Reason,
					Message = final.Message,
					FilesChanged = true,
					Updated = final.Updated + hopResult.Updated,
					Deleted = final.Deleted + hopResult.Deleted,
					Bytes = final.Bytes + hopResult.Bytes,
					Session = final.Session,
					KeptOpenPaths = final.KeptOpenPaths.Concat(hopResult.KeptOpenPaths).Distinct(StringComparer.OrdinalIgnoreCase).ToList(),
					BaseChange = final.BaseChange,
					PutBackPaths = final.PutBackPaths.Concat(hopResult.PutBackPaths).Distinct(StringComparer.OrdinalIgnoreCase).ToList(),
					LoginRequired = final.LoginRequired,
					HopChange = hopChange,
				};
			}
			finally
			{
				await configUpdate;
			}
		}

		/// <summary>
		/// Whether a sync from one revision to another should go through a revision between them first: a revision mirroring the changelist
		/// Perforce has the workspace's files at, when that lies strictly between the workspace's revision and the target. Perforce writes files
		/// outside UGS (P4V's Get Latest, a sync in Perforce mode), which leaves the files at that changelist while Lore believes they are at
		/// its own revision; Lore then finds every such file modified and names only a few of them per refusal. From the intermediate revision,
		/// Lore accepts them as they are, and the sync to the target writes only what changed since.
		/// </summary>
		/// <param name="instanceNumber">Number of the workspace's revision</param>
		/// <param name="candidateNumber">Number of the revision that mirrors Perforce's changelist</param>
		/// <param name="targetNumber">Number of the revision the sync is going to</param>
		public static bool ShouldHop(long instanceNumber, long candidateNumber, long targetNumber)
		{
			return candidateNumber > instanceNumber && candidateNumber < targetNumber;
		}

		/// <summary>
		/// Finds the revision a refused sync should go to first (see <see cref="ShouldHop"/>), or null to carry on as before: when Perforce
		/// can't say where the files are, or the changelist has no mirrored revision, or it isn't between the workspace's revision and the target
		/// </summary>
		static async Task<LoreIndexEntry?> FindHopTargetAsync(LoreRevisionIndex index, Func<CancellationToken, Task<int?>> getHaveChange, long instanceNumber, LoreIndexEntry target, ILogger logger, CancellationToken cancellationToken)
		{
			int? haveChange = await getHaveChange(cancellationToken);
			if (haveChange == null || haveChange.Value <= 0)
			{
				return null;
			}
			LoreIndexEntry? candidate;
			try
			{
				candidate = await ResolveChangeAsync(index, haveChange.Value, cancellationToken);
			}
			catch (LoreException ex)
			{
				logger.LogWarning("Lore: couldn't find the revision mirroring CL {Change}, where Perforce has the workspace's files ({Message}).", haveChange.Value, ex.Message);
				return null;
			}
			if (candidate == null || !ShouldHop(instanceNumber, candidate.Value.Number, target.Number))
			{
				return null;
			}
			return candidate;
		}

		static async Task UpdateConfigFilesAsync(LoreCli cli, DirectoryReference storeDir, LoreWorkspaceSettings settings, ProjectInfo project, LoreRevisionIndex index, ILogger logger, CancellationToken cancellationToken)
		{
			if (index.Newest == null)
			{
				return;
			}
			try
			{
				await LoreConfigFiles.UpdateAsync(cli, storeDir, settings, project.BranchPath + project.ProjectPath, index.Newest.Value.Signature, cancellationToken);
			}
			catch (Exception ex) when (ex is LoreException or IOException)
			{
				logger.LogWarning("Couldn't update UGS's config files from the Lore mirror: {Message}", ex.Message);
			}
		}

		static async Task<LoreTransferResult> TransferFilesAsync(WorkspaceUpdateContext context, ProjectInfo project, DirectoryReference root, LoreWorkspaceSettings settings, LoreCli workspace, LoreSession session, List<string> view, ProgressValue progress, Action beforeWrite, Func<CancellationToken, Task<HashSet<string>?>> getOpenedPaths, Func<IReadOnlyList<string>, CancellationToken, Task<bool?>>? hasNewerInPerforce, Func<IReadOnlyList<string>, CancellationToken, Task<HashSet<string>?>>? getAlwaysWritablePaths, Func<IReadOnlyList<string>, int, CancellationToken, Task<bool>>? recordInPerforce, PerfTraceScope trace, ILogger logger, CancellationToken cancellationToken, Func<long, LoreIndexEntry, CancellationToken, Task<LoreIndexEntry?>>? findHopTarget = null)
		{
			LoreIndexEntry? target = session.Target;

			// Where the volume's change journal is before this sync changes anything: the changes since the last sync end here
			LoreJournalPosition? syncStart = LoreChangeJournal.GetPosition(root);

			// A file a line-ending conversion was rewriting when it was killed goes back first: left half written, it would look like an edit
			try
			{
				LoreLineEndings.RecoverInterruptedConversions(project.DataFolder, logger);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				return Fail(trace, "conversion_recovery", $"Couldn't put back a file an interrupted line-ending conversion was rewriting ({ex.Message}); nothing was changed. Close any program using it and sync again.");
			}

			// Put back the user's files from syncs that were interrupted after setting them aside
			try
			{
				using PerfTraceScope traceRecover = PerfTrace.Phase("lore_recover");
				await RecoverInterruptedSyncsAsync(workspace, project, root, settings.AllWrite, getOpenedPaths, logger, cancellationToken);
			}
			catch (Exception ex) when (ex is LoreException or IOException or UnauthorizedAccessException)
			{
				logger.LogWarning("Lore: couldn't finish an interrupted sync's restore of your files ({Message}); they're under {Folder}.", ex.Message, DirectoryReference.Combine(project.DataFolder, "lore-kept"));
			}

			// Plan: what changes between the workspace's revision and the target, inside the view
			LoreInstanceState instance;
			List<LoreDiffEntry> plan;
			bool viewChanged = false;
			using (PerfTraceScope tracePlan = PerfTrace.Phase("lore_plan"))
			{
				try
				{
					instance = await workspace.GetStateAsync(cancellationToken);

					// A different filter (the user's, or another stream's config defining other sync categories) means a different view. One
					// that was interrupted is completed first.
					LoreViewChange? interruptedViewChange = LoreViewChange.Load(project.DataFolder);
					if (interruptedViewChange != null || !ViewMatches(root, view))
					{
						string? problem = await ApplyViewChangeAsync(session, project, root, view, instance.Revision, interruptedViewChange, settings.AllWrite, getOpenedPaths, getAlwaysWritablePaths, logger, cancellationToken);
						if (problem != null)
						{
							return Fail(trace, "filter_changed", problem);
						}
						viewChanged = true;
						tracePlan.Set("view_updated", true);
					}

					plan = (instance.Revision == target.Value.Signature) ? new List<LoreDiffEntry>() : (await workspace.DiffRevisionsAsync(instance.Revision, target.Value.Signature, cancellationToken)).Where(x => x.IsFile).ToList();
				}
				catch (LoreException ex)
				{
					return Fail(trace, "plan_failed", $"Unable to work out the changes: {ex.Message}");
				}
				tracePlan.Set("from_revision", instance.RevisionNumber);
				tracePlan.Set("files", plan.Count);
				tracePlan.Set("deletes", plan.Count(x => x.Kind == LoreChangeKind.Deleted));
			}
			logger.LogInformation("Lore: revision {From} -> {To} (CL {Change}): {Count} files to update, {Deletes} to delete.", instance.RevisionNumber, target.Value.Number, target.Value.Change, plan.Count(x => x.Kind != LoreChangeKind.Deleted), plan.Count(x => x.Kind == LoreChangeKind.Deleted));

			// The files the sync changes, with the old paths of moves
			List<string> plannedPaths = plan.Select(x => x.Path).Concat(plan.Where(x => x.FromPath != null).Select(x => x.FromPath!)).ToList();
			if (plan.Count == 0)
			{
				// Prototype: no files differ in the view, so Lore doesn't run and the instance stays at its revision, which may not be the
				// target's: provisional records are settled against the changelist it mirrors (the caller's record step settles at the target)
				if (instance.Revision != target.Value.Signature && LoreSyncedRecords.IsActive(project.DataFolder) && LoreSyncedRecords.LoadPending(project.DataFolder).Provisional.Count > 0)
				{
					int? instanceChange = await GetChangeOfRevisionAsync(session.Monitor, session.Index, instance.Revision, cancellationToken);
					if (instanceChange == null)
					{
						return Fail(trace, "no_change", $"Couldn't find which changelist the workspace's Lore revision ({instance.RevisionNumber}, {instance.Revision}) mirrors; nothing was changed. Try the sync again; if it keeps failing, run 'ugs lore-check'.");
					}
					LoreSyncedRecords.SettleProvisional(project.DataFolder, instanceChange.Value);
				}
				await ConvertBatchFilesOnceAsync(workspace, root, instance.Revision, logger, cancellationToken);
				IReadOnlyList<string> checkPutBack = await CheckWorkspaceAsync(session, project, root, Array.Empty<string>(), Array.Empty<LoreDiffEntry>(), syncStart, getOpenedPaths, hasNewerInPerforce, trace, logger, cancellationToken);
				trace.Set("result", "up_to_date");
				return new LoreTransferResult { Result = WorkspaceUpdateResult.Success, Reason = "up_to_date", FilesChanged = viewChanged, Message = "Workspace files are already at the target revision.", Session = session, PutBackPaths = checkPutBack };
			}

			// Perforce keeps files that aren't open read-only, but Lore can't update read-only files (Access is denied): make the files this
			// sync changes writable, and read-only again once Lore has written them, unless the client uses allwrite (recorded at takeover).
			// Which files were read-only also tells Perforce's writes apart from the user's edits, if Lore finds the files modified.
			bool allWrite = settings.AllWrite;
			bool recordsSyncedFiles = LoreSyncedRecords.IsActive(project.DataFolder);
			HashSet<FileReference> madeWritable = new HashSet<FileReference>();
			HashSet<FileReference> addedBefore = new HashSet<FileReference>();
			HashSet<FileReference> addedReadOnly = new HashSet<FileReference>();
			HashSet<FileReference> wasWritable = new HashSet<FileReference>();
			List<FileReference> toMakeWritable = new List<FileReference>();
			foreach (LoreDiffEntry entry in plan)
			{
				FileReference file = FileReference.Combine(root, entry.Path);
				if (entry.Kind == LoreChangeKind.Added)
				{
					if (FileReference.Exists(file))
					{
						addedBefore.Add(file);
						if (IsReadOnly(file))
						{
							addedReadOnly.Add(file);
						}
					}
				}
				else if (IsReadOnly(file))
				{
					toMakeWritable.Add(file);
				}
				else if (FileReference.Exists(file))
				{
					// Writable before the sync: open in Perforce or being edited, so it stays writable (Lore only replaces it if unmodified)
					wasWritable.Add(file);
				}
				if (entry.FromPath != null)
				{
					FileReference fromFile = FileReference.Combine(root, entry.FromPath);
					if (IsReadOnly(fromFile))
					{
						toMakeWritable.Add(fromFile);
					}
				}
			}
			List<FileReference> written = plan.Where(x => x.Kind != LoreChangeKind.Deleted).Select(x => FileReference.Combine(root, x.Path)).ToList();
			Dictionary<FileReference, FileReference?> kept = new Dictionary<FileReference, FileReference?>(); // null: keep the file deleted

			// The sync's journal, written before any file changes: the files that should be read-only when it's done, so the next sync puts
			// the attribute back if this one is interrupted; later also the user's files it sets aside (see RecoverInterruptedSyncsAsync)
			DirectoryReference keptDir = DirectoryReference.Combine(project.DataFolder, "lore-kept", $"{DateTime.UtcNow.ToString("yyyyMMdd-HHmmss", System.Globalization.CultureInfo.InvariantCulture)}-{Environment.ProcessId}");
			FileReference journalFile = FileReference.Combine(keptDir, LoreKeptJournal.FileName);
			LoreKeptJournal journal = LoreKeptJournal.ForCurrentProcess();
			journal.TargetRevision = target.Value.Signature;
			if (!allWrite)
			{
				journal.ReadOnlyAfter.AddRange(written.Concat(toMakeWritable).Distinct().Where(x => !wasWritable.Contains(x)).Select(x => x.MakeRelativeTo(root).Replace('\\', '/')));
			}
			foreach (LoreDiffEntry entry in plan)
			{
				journal.Planned[entry.Path] = entry.Kind switch
				{
					LoreChangeKind.Deleted => 'D',
					LoreChangeKind.Modified => 'M',
					_ => addedBefore.Contains(FileReference.Combine(root, entry.Path)) ? 'a' : 'A',
				};
				if (entry.FromPath != null)
				{
					journal.Planned[entry.FromPath] = 'D';
				}
			}
			s_activeJournals[journalFile.FullName] = 0;
			using (PerfTrace.Phase("lore_journal", ("files", journal.Planned.Count)))
			{
				journal.Save(journalFile);
			}

			// Puts the read-only attribute back after a failed transfer: on the files made writable above, and on files Lore added. Kept files
			// stay as the user had them.
			bool attributesDone = false;
			void RestoreAttributes()
			{
				attributesDone = true;
				if (!allWrite)
				{
					foreach (FileReference file in madeWritable.Where(x => !kept.ContainsKey(x)))
					{
						SetReadOnly(file, true);
					}
					foreach (LoreDiffEntry entry in plan.Where(x => x.Kind == LoreChangeKind.Added))
					{
						FileReference file = FileReference.Combine(root, entry.Path);
						if (!addedBefore.Contains(file) && !kept.ContainsKey(file))
						{
							SetReadOnly(file, true);
						}
					}
				}
			}

			// However the transfer ends (short of the process dying), the user's files go back, attributes are restored and the journal closes
			bool keptRestored = false;
			void RestoreKeptOnce()
			{
				if (!keptRestored)
				{
					keptRestored = true;
					RestoreKept(kept, journal, root, logger);
				}
			}
			using DeferredAction closeJournal = new DeferredAction(() =>
			{
				RestoreKeptOnce();
				if (!attributesDone)
				{
					RestoreAttributes();
				}
				CloseJournal(journal, journalFile);
			});

			// Rolls back what Lore wrote if the sync stops after Lore started (see RollBackAsync). If that fails too, the journal stays, and
			// the next sync tries again.
			bool rolledBack = false;
			async Task RollBackAfterFailureAsync()
			{
				if (rolledBack || !journal.LoreStarted)
				{
					return;
				}
				rolledBack = true;
				try
				{
					await RollBackAsync(workspace, root, journal, allWrite, logger, CancellationToken.None);
					journal.LoreStarted = false;
				}
				catch (Exception ex) when (ex is LoreException or IOException or UnauthorizedAccessException)
				{
					logger.LogWarning("Lore: couldn't roll back the files the unfinished sync changed ({Message}); the next sync tries again.", ex.Message);
				}
			}

			foreach (FileReference file in toMakeWritable)
			{
				if (SetReadOnly(file, false))
				{
					madeWritable.Add(file);
				}
			}

			// Lore waits forever on a file another program holds open (eg. the editor, a viewer), so check before it starts
			if (plan.Count <= MaxFilesToCheckInUse)
			{
				List<string> inUse;
				using (PerfTrace.Phase("lore_files_in_use", ("files", plan.Count)))
				{
					inUse = FindFilesInUse(root, plannedPaths);
				}
				if (inUse.Count > 0)
				{
					trace.Set("files_in_use", inUse.Count);
					return Fail(trace, "files_in_use", $"{inUse.Count} files this sync changes are in use by another program (eg. the editor or a viewer): {LoreCheck.Summarize(inUse)}. Close them and sync again.");
				}
			}

			// The changelist the workspace is at now: the base of edits kept through the sync, and the revision Perforce is told for files put
			// back. If neither the index nor the revision's metadata has it, the sync stops here, before anything changes, rather than use 0
			// (#none, "not on disk", to Perforce).
			int? currentChange = await GetChangeOfRevisionAsync(session.Monitor, session.Index, instance.Revision, cancellationToken);
			if (currentChange == null)
			{
				return Fail(trace, "no_change", $"Couldn't find which changelist the workspace's Lore revision ({instance.RevisionNumber}, {instance.Revision}) mirrors; nothing was changed. Try the sync again; if it keeps failing, run 'ugs lore-check'.");
			}
			int baseChange = currentChange.Value;
			if (recordsSyncedFiles)
			{
				// Records left provisional by an earlier sync that stopped (killed, cancelled, conflicts) once Lore had or hadn't written them
				LoreSyncedRecords.SettleProvisional(project.DataFolder, baseChange);
			}

			// Perforce's open files, asked for at most once per sync
			HashSet<string>? cachedOpenedPaths = null;
			bool openedQueried = false;
			async Task<HashSet<string>?> GetOpenedPathsOnceAsync(CancellationToken ct)
			{
				if (!openedQueried)
				{
					cachedOpenedPaths = await getOpenedPaths(ct);
					openedQueried = true;
				}
				return cachedOpenedPaths;
			}

			// Writable files the sync changes may be open in Perforce, and are then kept below. If Perforce can't say which are open, the
			// sync stops before anything changes, as a Perforce mode sync would: keeping them all would leave them at their old content.
			bool WasWritableBeforeSync(FileReference file) => FileReference.Exists(file) && (allWrite || (!IsReadOnly(file) && !madeWritable.Contains(file)));
			List<string> writableChanged = plan.Where(x => x.Kind != LoreChangeKind.Added && wasWritable.Contains(FileReference.Combine(root, x.Path))).Select(x => x.Path)
				.Concat(plan.Where(x => x.FromPath != null && WasWritableBeforeSync(FileReference.Combine(root, x.FromPath))).Select(x => x.FromPath!))
				.Distinct(StringComparer.OrdinalIgnoreCase)
				.ToList();
			if (writableChanged.Count > 0 && !allWrite && await GetOpenedPathsOnceAsync(cancellationToken) == null)
			{
				return Fail(trace, "opened_unknown", $"Couldn't ask Perforce which files are open, and {writableChanged.Count} writable files this sync changes may be (eg. {writableChanged[0]}); nothing was changed. Log in to Perforce and sync again.");
			}

			// Transfer. Counts come from the plan (Lore's per-file events don't distinguish deletes reliably); bytes from the final progress.
			beforeWrite();
			int updated = written.Count;
			int deleted = plan.Count - updated;
			long bytes;
			List<string> keptPaths = new List<string>();
			List<string> keptOpenPaths = new List<string>();
			List<string> putBackPaths = new List<string>();
			List<string> perforceWrote = new List<string>();

			// If putting back the files Perforce wrote fails, the ones still as Perforce left them keep the have revision it gave them, rather
			// than the provisional one (files in the way of files the sync adds were deleted, and count if they're still there)
			async Task ForgetNotPutBackAsync()
			{
				HashSet<string> addedPaths = new HashSet<string>(plan.Where(x => x.Kind == LoreChangeKind.Added).Select(x => x.Path), StringComparer.OrdinalIgnoreCase);
				List<string> notPutBack = await LoreCheck.FindNotPutBackAsync(workspace, root, putBackPaths.Where(x => !addedPaths.Contains(x)), putBackPaths.Where(x => addedPaths.Contains(x)), logger);
				LoreHavePending.RemoveProvisional(project.DataFolder, notPutBack);
			}

			// Files the sync changes that are missing from the disk: Lore's check for local changes doesn't report them (0.10.0), and writes
			// them. Perforce mode never writes a file open in Perforce, so ones open (eg. for delete) stay deleted, kept as the open files Lore
			// reports are (and handed to Perforce's resolve after the sync). Perforce is asked only if there are any; if it can't say, they're
			// all kept deleted, rather than guess. Missing files that aren't open are written, as Perforce's sync writes them.
			List<string> missingChanged = plan.Where(x => x.Kind == LoreChangeKind.Modified && !FileReference.Exists(FileReference.Combine(root, x.Path))).Select(x => x.Path).ToList();
			if (missingChanged.Count > 0)
			{
				HashSet<string>? openedPaths = await GetOpenedPathsOnceAsync(cancellationToken);
				List<string> keepDeleted = missingChanged.Where(x => openedPaths == null || openedPaths.Contains(x)).ToList();
				trace.Set("missing_changed", missingChanged.Count);
				trace.Set("kept_deleted", keepDeleted.Count);
				if (keepDeleted.Count > 0)
				{
					foreach (string path in keepDeleted)
					{
						kept[FileReference.Combine(root, path)] = null;
						keptPaths.Add(path);
						if (openedPaths != null)
						{
							keptOpenPaths.Add(path);
						}
						journal.Files[path] = null;
					}
					journal.Save(journalFile);
					LoreKeptFiles keptFiles = LoreKeptFiles.Load(project.DataFolder);
					foreach (string path in keepDeleted)
					{
						keptFiles.Add(path, baseChange);
					}
					keptFiles.Save(project.DataFolder);
					if (openedPaths == null)
					{
						logger.LogWarning("Lore: couldn't check which files are open in Perforce, so none of the {Count} missing files this sync changes will be written: {Files}", keepDeleted.Count, LoreCheck.Summarize(keepDeleted));
					}
					else
					{
						logger.LogInformation("Lore: {Count} files the sync changes are open in Perforce and deleted locally (eg. open for delete); they stay deleted, as in Perforce mode: {Files}", keepDeleted.Count, LoreCheck.Summarize(keepDeleted));
					}
				}
			}

			// Files the sync changes that are open in Perforce but unmodified: Lore doesn't report them as local changes, so it would replace
			// them, leaving Perforce's open revision describing other content (after a backward sync, an edit then submits as an undo of the
			// newer changes). Perforce mode never writes an open file, so they're kept like the open files Lore reports. Move sources the sync
			// made writable above were read-only, so not open.
			writableChanged.RemoveAll(x => kept.ContainsKey(FileReference.Combine(root, x)));
			if (writableChanged.Count > 0)
			{
				HashSet<string>? openedPaths = await GetOpenedPathsOnceAsync(cancellationToken);
				// Perforce couldn't say only on an allwrite client (checked before the transfer), where writable doesn't hint at open
				List<string> keepOpen = writableChanged.Where(x => openedPaths != null && openedPaths.Contains(x)).ToList();
				trace.Set("open_unmodified_kept", keepOpen.Count);
				if (keepOpen.Count > 0)
				{
					foreach (string path in keepOpen)
					{
						FileReference file = FileReference.Combine(root, path);
						FileReference keptFile = FileReference.Combine(keptDir, path);
						DirectoryReference.CreateDirectory(keptFile.Directory);
						FileReference.Copy(file, keptFile, true);
						kept[file] = keptFile;
						keptPaths.Add(path);
						keptOpenPaths.Add(path);
						journal.Files[path] = keptFile.MakeRelativeTo(keptDir);
					}
					journal.Save(journalFile);
					LoreKeptFiles keptFiles = LoreKeptFiles.Load(project.DataFolder);
					foreach (string path in keepOpen)
					{
						keptFiles.Add(path, baseChange);
					}
					keptFiles.Save(project.DataFolder);
					logger.LogInformation("Lore: {Count} files open in Perforce have a new revision in this sync; they stay as they are, as in Perforce mode (open files without one aren't touched): {Files}", keepOpen.Count, LoreCheck.Summarize(keepOpen));
				}
			}

			// Prototype: a backward sync records the files it's about to write at its changelist first, so an interruption leaves Perforce older
			// than the disk (a resolve), not newer (an undo). Only files nobody edited (read-only, made writable for Lore, or missing), not kept
			// or open; writable ones keep being recorded after Lore writes. A file kept since an earlier round goes back to the disk's changelist.
			HashSet<string> preRecorded = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			async Task RecordBeforeWritingAsync()
			{
				Stopwatch preRecordTimer = Stopwatch.StartNew();
				HashSet<string>? openedPaths = await GetOpenedPathsOnceAsync(cancellationToken);
				if (openedPaths == null)
				{
					throw new LoreHaveFloorException("Perforce couldn't say which files are open, so the files of this backward sync couldn't be recorded before Lore writes them; nothing was written. Sync again once Perforce is reachable.");
				}
				HashSet<string> keptNow = new HashSet<string>(keptPaths, StringComparer.OrdinalIgnoreCase);
				bool Unedited(string path)
				{
					FileReference file = FileReference.Combine(root, path);
					return !FileReference.Exists(file) || madeWritable.Contains(file) || IsReadOnly(file);
				}
				HashSet<string> wanted = new HashSet<string>(plannedPaths.Where(x => !keptNow.Contains(x) && !openedPaths.Contains(x) && (preRecorded.Contains(x) || Unedited(x))), StringComparer.OrdinalIgnoreCase);
				List<string> back = preRecorded.Where(x => !wanted.Contains(x)).ToList();
				List<string> ahead = wanted.Where(x => !preRecorded.Contains(x)).OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToList();
				// Only files with the instance's content: one P4V wrote at another (possibly older) revision keeps Perforce's record until Lore
				// writes it, as before
				List<string> existing = ahead.Where(x => FileReference.Exists(FileReference.Combine(root, x))).ToList();
				if (existing.Count > 0)
				{
					HashSet<string> unmodified = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
					try
					{
						foreach (IReadOnlyList<string> batch in LorePerforceSync.SplitIntoBatches(existing, LoreCheck.BatchSize))
						{
							unmodified.UnionWith(await workspace.GetUnmodifiedPathsAsync(batch, instance.Revision, cancellationToken));
						}
					}
					catch (LoreException ex)
					{
						logger.LogWarning("Lore: couldn't check the files of this backward sync against the workspace's revision ({Message}); they're recorded after Lore writes them.", ex.Message);
					}
					HashSet<string> existingSet = new HashSet<string>(existing, StringComparer.OrdinalIgnoreCase);
					ahead.RemoveAll(x => existingSet.Contains(x) && !unmodified.Contains(x));
				}
				if (back.Count > 0)
				{
					if (!await recordInPerforce!(back, baseChange, cancellationToken))
					{
						throw new LoreHaveFloorException($"Perforce couldn't record {back.Count} kept files back at CL {baseChange} (see the log); nothing was written. The next sync records them.");
					}
					LoreSyncedRecords.UnmarkPreRecorded(project.DataFolder, back);
					preRecorded.ExceptWith(back);
				}
				if (ahead.Count > 0)
				{
					// Marked first, so an interruption while Perforce records them still settles them against the disk
					LoreSyncedRecords.MarkPreRecorded(project.DataFolder, ahead, target.Value.Change);
					preRecorded.UnionWith(ahead);
					FaultPoint("prerecord_marked");
					if (!await recordInPerforce!(ahead, target.Value.Change, cancellationToken))
					{
						throw new LoreHaveFloorException($"Perforce couldn't record the files of this backward sync at CL {target.Value.Change} before Lore writes them (see the log); nothing was written. The next sync puts the records back.");
					}
					logger.LogInformation("Lore: recorded {Count:N0} files at CL {Change} in Perforce before writing them (a backward sync) in {Time:n1}s.", ahead.Count, target.Value.Change, preRecordTimer.Elapsed.TotalSeconds);
				}
				FaultPoint("after_prerecord");
			}

			List<string> clobberedPaths = new List<string>();
			HashSet<FileReference> alwaysWritablePaths = new HashSet<FileReference>();
			Stopwatch syncTimer = Stopwatch.StartNew();
			using (PerfTraceScope traceSync = PerfTrace.Phase("lore_sync", ("files", plan.Count)))
			{
				Progress<LoreProgress> loreProgress = new Progress<LoreProgress>(x =>
				{
					long done = x.Files + x.Deletes;
					long total = Math.Max(x.TotalFiles + x.TotalDeletes, 1);
					progress.Set($"Syncing files... ({done:N0}/{total:N0})", Math.Min((float)done / total, 1.0f));
				});

				LoreSyncResult syncResult;
				HashSet<string> localChangesHandled = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
				try
				{
					for (int attempt = 0; ; attempt++)
					{
						try
						{
							if (!journal.LoreStarted)
							{
								journal.LoreStarted = true;
								journal.Save(journalFile);
								HoldFileFault(root);
							}
							if (recordsSyncedFiles)
							{
								// Prototype: until Perforce has the records, the open-file check treats these files as unknown (see LoreSyncedRecords)
								LoreSyncedRecords.AddProvisional(project.DataFolder, plannedPaths, keptPaths, target.Value.Change);
								if (recordInPerforce != null && target.Value.Change < baseChange)
								{
									await RecordBeforeWritingAsync();
								}
							}
							syncResult = await workspace.SyncAsync(target.Value.Signature, false, loreProgress, null, cancellationToken);
							break;
						}
						catch (LoreLocalChangesException ex) when (attempt == 0 || (attempt < MaxLocalChangeRounds && ex.Paths.Count > 0 && !ex.Paths.Any(localChangesHandled.Contains)))
						{
							// Lore may report more files once the ones it reported are dealt with: each new set is handled the same way, a few times
							// at most. A file reported again wasn't put right by the reset, and the sync stops (below) rather than loop.
							localChangesHandled.UnionWith(ex.Paths);
							// Lore wrote nothing, so a sync that stops from here (eg. to ask which files to overwrite) leaves nothing of Lore's to roll
							// back: the next sync would otherwise roll back the planned files, bringing back a file open for delete
							journal.LoreStarted = false;
							journal.Save(journalFile);

							// The first refusal: if Perforce has the files at another changelist than Lore's revision, the sync goes through that one first
							// (back in TransferAsync), rather than deal with the files a few at a time
							if (attempt == 0 && findHopTarget != null)
							{
								LoreIndexEntry? hopTarget = await findHopTarget(instance.RevisionNumber, target.Value, cancellationToken);
								if (hopTarget != null)
								{
									RestoreAttributes();
									trace.Set("result", "needs_hop");
									return new LoreTransferResult { Result = WorkspaceUpdateResult.FailedToSync, Reason = "needs_hop", Message = $"Lore refused the sync for local changes; going through CL {hopTarget.Value.Change} first.", FilesChanged = kept.Count > 0, Session = session, HopTo = hopTarget };
								}
							}

							// Lore checks for local modifications before writing anything. They're handled as Perforce mode handles the files a sync
							// would replace:
							//  * Files open in Perforce are never overwritten, even with -Clobber: Perforce leaves them as they are and schedules a
							//    resolve. Here they keep their content (or stay deleted), based on the previous changelist (see LorePerforceSync.PrepareOpenFilesAsync).
							//  * Read-only and missing files weren't edited: Perforce wrote them outside UGS (eg. P4V's Get Latest, or reverting a
							//    file), or they were deleted. Perforce overwrites such files without asking, and so does this.
							//  * Other files are edits made without checking the files out: ask which to overwrite (clobber), and keep the others.
							// Asking Perforce which files are open is the only Perforce command a Lore mode sync runs, and only in this case.
							traceSync.Set("local_changes", ex.Paths.Count);
							HashSet<string>? openedPaths = await GetOpenedPathsOnceAsync(cancellationToken);
							traceSync.Set("opened_known", openedPaths != null);
							bool clobberAll = context.Options.HasFlag(WorkspaceUpdateOptions.Clobber);
							// Batch files UGS put back to CRLF (LoreLineEndings) are just reset, then put back to CRLF after the sync
							// The planned ones too, as Lore names only a few files per round: without Perforce's list of open files nothing is added
							HashSet<string> keepPlanned = (openedPaths == null) ? new HashSet<string>(plannedPaths, StringComparer.OrdinalIgnoreCase) : new HashSet<string>(openedPaths.Concat(kept.Keys.Select(x => x.MakeRelativeTo(root).Replace('\\', '/'))), StringComparer.OrdinalIgnoreCase);
							HashSet<string> crlfBatchFiles = LoreLineEndings.GetBatchFilesToReset(root, ex.Paths, plannedPaths, keepPlanned);
							// Batch files Perforce wrote outside UGS (LF, read-only) differ from Lore's CRLF ones whatever revision they're compared with, so
							// Lore names a few of them per round and the rounds run out: the planned ones are dealt with together. They're small, and
							// handled like the named ones below (a read-only file that isn't open wasn't edited, and Perforce overwrites it too).
							List<string> plannedBatchFiles = plannedPaths
								.Where(x => LoreLineEndings.IsBatchFile(x) && !keepPlanned.Contains(x) && !crlfBatchFiles.Contains(x) && !ex.Paths.Contains(x, StringComparer.OrdinalIgnoreCase))
								.Where(x =>
								{
									FileReference f = FileReference.Combine(root, x);
									return FileReference.Exists(f) && !allWrite && (madeWritable.Contains(f) || addedReadOnly.Contains(f) || IsReadOnly(f));
								})
								.ToList();
							if (plannedBatchFiles.Count > 0)
							{
								logger.LogInformation("Lore: also resetting {Count:N0} planned batch files that are read-only and not open in Perforce, as Lore names only a few files per round.", plannedBatchFiles.Count);
							}
							Dictionary<string, LocalChange> changes = new Dictionary<string, LocalChange>(StringComparer.OrdinalIgnoreCase);
							foreach (string path in ex.Paths.Concat(plannedBatchFiles).Where(x => !crlfBatchFiles.Contains(x)))
							{
								FileReference file = FileReference.Combine(root, path);
								bool exists = FileReference.Exists(file);
								bool readOnly = exists && !allWrite && (madeWritable.Contains(file) || addedReadOnly.Contains(file) || IsReadOnly(file));
								bool opened = (openedPaths != null) ? openedPaths.Contains(path) : !readOnly;
								changes[path] = opened ? LocalChange.Opened : (!exists || readOnly) ? LocalChange.NotEdited : LocalChange.Edited;
							}
							if (openedPaths == null && changes.Values.Any(x => x == LocalChange.Opened))
							{
								logger.LogWarning("Lore: couldn't check which files are open in Perforce, so none of the {Count} writable or missing files Lore found modified will be overwritten.", changes.Values.Count(x => x == LocalChange.Opened));
							}

							// Files Perforce keeps writable (+w types, eg. tools' binaries a local build rewrites) aren't edits to Perforce: its sync
							// overwrites them even when they differ, without asking, and leaves them writable
							List<string> editedPaths = changes.Where(x => x.Value == LocalChange.Edited).Select(x => x.Key).ToList();
							if (editedPaths.Count > 0 && getAlwaysWritablePaths != null)
							{
								HashSet<string>? alwaysWritable = await getAlwaysWritablePaths(editedPaths, cancellationToken);
								foreach (string path in editedPaths.Where(x => alwaysWritable != null && alwaysWritable.Contains(x)))
								{
									changes[path] = LocalChange.AlwaysWritable;
									alwaysWritablePaths.Add(FileReference.Combine(root, path));
								}
								if (alwaysWritablePaths.Count > 0)
								{
									logger.LogInformation("Lore: {Count} files Perforce keeps writable (+w) differ from the workspace's revision; overwriting them, as Perforce does: {Files}", alwaysWritablePaths.Count, LoreCheck.Summarize(changes.Where(x => x.Value == LocalChange.AlwaysWritable).Select(x => x.Key)));
								}
							}

							int numNewFilesToClobber = 0;
							foreach ((string path, LocalChange change) in changes)
							{
								if (change == LocalChange.Edited && context.ClobberFiles.TryAdd(FileReference.Combine(root, path).FullName, true) && !clobberAll && !IsRewrittenVersionFile(path))
								{
									numNewFilesToClobber++;
								}
							}
							if (numNewFilesToClobber > 0)
							{
								RestoreAttributes();
								trace.Set("result", "files_to_clobber");
								return new LoreTransferResult { Result = WorkspaceUpdateResult.FilesToClobber, Reason = "files_to_clobber", Message = $"Cancelled sync after checking files to clobber ({numNewFilesToClobber} new files).", Session = session };
							}

							// Files to keep are copied aside. Then every locally modified file goes back to the workspace's revision so the sync can go
							// ahead: tracked files are reset, and local files in the way of files the sync adds are deleted.
							HashSet<string> addedPaths = new HashSet<string>(plan.Where(x => x.Kind == LoreChangeKind.Added).Select(x => x.Path), StringComparer.OrdinalIgnoreCase);
							HashSet<string> deletedPaths = new HashSet<string>(plan.Where(x => x.Kind == LoreChangeKind.Deleted).Select(x => x.Path).Concat(plan.Where(x => x.Kind == LoreChangeKind.Moved && x.FromPath != null).Select(x => x.FromPath!)), StringComparer.OrdinalIgnoreCase);
							List<string> resetPaths = new List<string>();
							List<string> notEditedPaths = new List<string>();
							int numOpened = 0;
							int numKept = 0;
							foreach ((string path, LocalChange change) in changes)
							{
								FileReference file = FileReference.Combine(root, path);
								bool keep = (change == LocalChange.Opened) || (change == LocalChange.Edited && !clobberAll && !(context.ClobberFiles.TryGetValue(file.FullName, out bool value) && value));
								if (keep && kept.ContainsKey(file))
								{
									// Kept before Lore ran (open in Perforce, see above): it's reset with the others, and put back after the sync
									numKept++;
								}
								else if (keep)
								{
									FileReference? keptFile = null;
									if (FileReference.Exists(file))
									{
										keptFile = FileReference.Combine(keptDir, path);
										DirectoryReference.CreateDirectory(keptFile.Directory);
										FileReference.Copy(file, keptFile, true);
									}
									kept[file] = keptFile;
									keptPaths.Add(path);
									numKept++;
									if (change == LocalChange.Opened)
									{
										numOpened++;
										if (openedPaths != null)
										{
											keptOpenPaths.Add(path);
										}
									}
								}
								else
								{
									clobberedPaths.Add(path);
									if (change == LocalChange.NotEdited)
									{
										notEditedPaths.Add(path);
									}
								}
							}

							// Before anything is overwritten: the journal of the copies (so an interrupted sync can put them back), and the base of
							// the kept files' edits (the changelist the workspace is at now), so the open-file check gives them the right base whatever happens
							if (kept.Count > 0)
							{
								foreach ((FileReference file, FileReference? keptFile) in kept)
								{
									journal.Files[file.MakeRelativeTo(root).Replace('\\', '/')] = keptFile?.MakeRelativeTo(keptDir);
								}
								journal.Save(journalFile);
							}
							if (keptPaths.Count > 0 || clobberedPaths.Count > 0)
							{
								LoreKeptFiles keptFiles = LoreKeptFiles.Load(project.DataFolder);
								foreach (string path in clobberedPaths)
								{
									keptFiles.BaseChanges.Remove(path);
								}
								foreach (string path in keptPaths)
								{
									keptFiles.Add(path, baseChange);
								}
								keptFiles.Save(project.DataFolder);
							}
							FaultPoint("after_keep");

							// The files Perforce wrote go back to the workspace's revision now, and on to the target's with the sync: Perforce's have revision (the
							// one it wrote) has to follow, even if the sync is cancelled or fails part-way and they're left at this one. Prototype: while
							// recording, at the older of the two, the base a record of an edit made after the sync can't undo changes from.
							if (notEditedPaths.Count > 0)
							{
								LoreHavePending.RecordProvisional(project.DataFolder, notEditedPaths, recordsSyncedFiles ? Math.Min(baseChange, target.Value.Change) : baseChange);
							}

							foreach (string path in changes.Keys.Concat(crlfBatchFiles))
							{
								FileReference file = FileReference.Combine(root, path);
								// Files the sync deletes go now, as Perforce's sync deletes them: resetting one Lore took for modified when deleting its
								// folder doesn't change its mind, as the content already matches (kept files were copied aside above and come back after)
								if (addedPaths.Contains(path) || deletedPaths.Contains(path))
								{
									FileUtils.ForceDeleteFile(file);
								}
								else
								{
									// Lore can't replace read-only files
									if (SetReadOnly(file, false))
									{
										madeWritable.Add(file);
									}
									resetPaths.Add(path);
								}
							}
							traceSync.Set("local_changes_opened", numOpened);
							traceSync.Set("local_changes_not_edited", notEditedPaths.Count);
							// Files open at the last sync were written by Perforce's revert or submit, which says nothing about the rest of the workspace
							HashSet<string> openedAtLastSync = LorePerforceSync.LoadOpenedAtLastSync(project.DataFolder);
							perforceWrote.AddRange(notEditedPaths.Where(x => !openedAtLastSync.Contains(x)));
							putBackPaths.AddRange(notEditedPaths);
							if (notEditedPaths.Count > 0)
							{
								logger.LogInformation("Lore: {Count} files were changed outside UGS but not edited (read-only, as Perforce leaves them after P4V's Get Latest or a revert, or deleted); updating them as Perforce would: {Files}", notEditedPaths.Count, String.Join(", ", notEditedPaths.Take(5)) + ((notEditedPaths.Count > 5) ? ", ..." : ""));
							}
							if (numOpened > 0)
							{
								logger.LogInformation("Lore: {Count} files the sync changes are open in Perforce; they keep your local changes, as in Perforce mode.", numOpened);
							}
							// This round's files: kept holds every file the sync keeps (eg. missing files kept deleted before Lore ran, and earlier rounds')
							logger.LogInformation("Lore: of the locally modified files this sync would overwrite, overwriting {Clobbered} and keeping {Kept} as they are.", changes.Count - numKept, numKept);
							try
							{
								if (resetPaths.Count > 0)
								{
									FaultPoint("before_reset");
									await workspace.ResetAsync(resetPaths, null, false, cancellationToken);
								}
							}
							catch (LoreException resetEx)
							{
								await ForgetNotPutBackAsync();
								RestoreKeptOnce();
								RestoreAttributes();
								trace.Set("result", "reset_failed");
								return new LoreTransferResult { Result = WorkspaceUpdateResult.FailedToSync, Reason = "reset_failed", Message = $"Lore couldn't reset the locally modified files: {resetEx.Message}", FilesChanged = true, Session = session };
							}
							FaultPoint("after_reset");
						}
						catch (LoreLocalChangesException ex)
						{
							// Lore refused again before writing anything (see above)
							journal.LoreStarted = false;
							journal.Save(journalFile);
							await ForgetNotPutBackAsync();
							RestoreKeptOnce();
							RestoreAttributes();
							trace.Set("result", "local_changes");
							string problem = (ex.Paths.Count > 0)
								? $"Lore still reports local changes after resetting them ({String.Join(", ", ex.Paths.Take(10))})."
								: $"Lore refused to sync because of local changes without naming the files ({ex.Result.ErrorMessage}). Options > Lore Mirror > Check Workspace Files... lists the files that differ; Lore's own log has the details.";
							return new LoreTransferResult { Result = WorkspaceUpdateResult.FailedToSync, Reason = "local_changes", Message = problem, FilesChanged = kept.Count > 0, Session = session };
						}
						catch (LoreHaveFloorException ex)
						{
							// Recording ahead of Lore failed before Lore wrote anything (the marks left settle at the next sync)
							journal.LoreStarted = false;
							journal.Save(journalFile);
							RestoreKeptOnce();
							RestoreAttributes();
							trace.Set("result", "record_before_write_failed");
							return new LoreTransferResult { Result = WorkspaceUpdateResult.FailedToSync, Reason = "record_before_write_failed", Message = ex.Message, FilesChanged = kept.Count > 0, Session = session };
						}
						catch (LoreException ex)
						{
							await RollBackAfterFailureAsync();
							RestoreKeptOnce();
							RestoreAttributes();
							trace.Set("result", "sync_failed");
							return new LoreTransferResult { Result = WorkspaceUpdateResult.FailedToSync, Reason = "sync_failed", Message = $"Lore sync failed: {ex.Message}", FilesChanged = true, Updated = updated, Deleted = deleted, Session = session };
						}
					}
				}
				catch (Exception) when (kept.Count > 0 || journal.LoreStarted)
				{
					// Cancelled, or an unexpected error, after Lore started or the user's files were set aside: roll back what Lore wrote and put
					// the user's files back before giving up (a long-running process like the GUI wouldn't see the journal as interrupted)
					await RollBackAfterFailureAsync();
					RestoreKeptOnce();
					RestoreAttributes();
					throw;
				}
				FaultPoint("after_sync");
				journal.LoreStarted = false;

				bytes = syncResult.FinalProgress?.TotalBytes ?? 0;
				traceSync.Set("updated", updated);
				traceSync.Set("deleted", deleted);
				traceSync.Set("bytes", bytes);
				traceSync.Set("lore_files", syncResult.FinalProgress?.Files);
				traceSync.Set("lore_deletes", syncResult.FinalProgress?.Deletes);
				traceSync.Set("conflicts", syncResult.Conflict);
				traceSync.Set("kept", kept.Count);
				if (syncResult.Conflict)
				{
					RestoreKeptOnce();
					if (recordsSyncedFiles)
					{
						// Lore wrote the revision (the next sync settles its records) except where it conflicted with local changes, which it
						// doesn't list: the planned files on disk that differ from the revision are taken as the user's
						List<string> onDisk = plan.Select(x => x.Path).Where(x => FileReference.Exists(FileReference.Combine(root, x))).ToList();
						HashSet<string> atTarget = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
						try
						{
							foreach (IReadOnlyList<string> batch in LorePerforceSync.SplitIntoBatches(onDisk, LoreCheck.BatchSize))
							{
								atTarget.UnionWith(await workspace.GetUnmodifiedPathsAsync(batch, target.Value.Signature, cancellationToken));
							}
							List<string> conflicting = onDisk.Where(x => !atTarget.Contains(x)).ToList();
							LoreSyncedRecords.ForgetProvisional(project.DataFolder, conflicting);
							// Recorded at the target before Lore wrote, but left as they were: back to the changelist on disk (else Perforce stays older)
							List<string> preRecordedConflicting = conflicting.Where(preRecorded.Contains).ToList();
							if (preRecordedConflicting.Count > 0 && recordInPerforce != null && await recordInPerforce(preRecordedConflicting, baseChange, cancellationToken))
							{
								LoreSyncedRecords.UnmarkPreRecorded(project.DataFolder, preRecordedConflicting);
							}
						}
						catch (LoreException ex)
						{
							logger.LogWarning("Lore: couldn't check which files conflicted ({Message}); all of them are recorded at CL {Change} by the next sync.", ex.Message, target.Value.Change);
						}
					}
					trace.Set("result", "sync_conflicts");
					return new LoreTransferResult { Result = WorkspaceUpdateResult.FailedToSync, Reason = "sync_conflicts", Message = "Lore reported conflicts with local changes; resolve them before syncing again.", FilesChanged = true, Updated = updated, Deleted = deleted, Bytes = bytes, Session = session };
				}
			}
			logger.LogInformation("Lore: wrote {Updated} files ({Size:n1} MB) and deleted {Deleted} in {Time:n1}s.", updated, bytes / (1024.0 * 1024.0), deleted, syncTimer.Elapsed.TotalSeconds);
			foreach (LoreDiffEntry entry in plan)
			{
				context.SyncedFiles.Add(FileReference.Combine(root, entry.Path).FullName);
			}

			// Files the user kept go back as they were, writable. Their edits are based on the workspace's previous changelist, not on the
			// target, as recorded before the reset, so preparing a submit gives them the right base (as Perforce mode leaves them at their old
			// have revision).
			RestoreKeptOnce();
			if (keptPaths.Count > 0)
			{
				logger.LogWarning("Lore: {Count} files this sync would have overwritten keep your local edits, based on CL {Change}; they don't have this sync's changes, and their base stays that changelist.", keptPaths.Count, baseChange);
			}

			if (!allWrite)
			{
				// Files Lore wrote, and files made writable for it that it didn't write (eg. reset ones), are read-only again. So are writable
				// files the user agreed to overwrite (clobber), as Perforce leaves them; open files stay writable.
				using PerfTraceScope traceReadOnly = PerfTrace.Phase("read_only", ("files", written.Count));
				HashSet<FileReference> clobbered = new HashSet<FileReference>(clobberedPaths.Select(x => FileReference.Combine(root, x)));
				foreach (FileReference file in written.Concat(madeWritable).Distinct())
				{
					if (!kept.ContainsKey(file) && !alwaysWritablePaths.Contains(file) && (!wasWritable.Contains(file) || clobbered.Contains(file)))
					{
						SetReadOnly(file, true);
					}
				}
			}
			attributesDone = true;
			if (journal.ReadOnlyAfter.Count > 0)
			{
				journal.ReadOnlyAfter.Clear();
				journal.Save(journalFile);
			}

			LoreLineEndings.ConvertBatchFilesToCrlf(root, written.Where(x => !kept.ContainsKey(x)).Select(x => x.MakeRelativeTo(root).Replace('\\', '/')), logger, cancellationToken);
			await ConvertBatchFilesOnceAsync(workspace, root, target.Value.Signature, logger, cancellationToken);

			// Files Perforce changed that this sync didn't touch
			putBackPaths.AddRange(await CheckWorkspaceAsync(session, project, root, perforceWrote, plan, syncStart, GetOpenedPathsOnceAsync, hasNewerInPerforce, trace, logger, cancellationToken));

			trace.Set("result", "success");
			return new LoreTransferResult { Result = WorkspaceUpdateResult.Success, Reason = "success", FilesChanged = true, Updated = updated, Deleted = deleted, Bytes = bytes, Session = session, KeptOpenPaths = keptOpenPaths, BaseChange = baseChange, PutBackPaths = putBackPaths };
		}

		/// <summary>
		/// Bookkeeping for the files a workspace check is about to put back at the workspace's revision (change, or 0 if unknown): Perforce
		/// is told their revision, and their kept records go, as whatever was kept there is gone
		/// </summary>
		public static void OnPutBack(ProjectInfo project, IReadOnlyList<string> paths, int change)
		{
			if (change > 0)
			{
				LoreHavePending.RecordProvisional(project.DataFolder, paths, change);
			}
			LoreKeptFiles.Forget(project.DataFolder, paths);
		}

		/// <summary>
		/// After a sync, puts back files Perforce changed outside UGS that the sync didn't touch, as Perforce mode's sync would (see
		/// <see cref="LoreCheck"/>), and returns them. Checks just the files Perforce can have rewritten since the last sync, unless a whole
		/// workspace check is called for:
		/// <list type="bullet">
		/// <item>Files Lore changed since the takeover (<see cref="LoreDriftedFiles"/>) whose size or timestamp changed: Perforce's revert or
		/// 'p4 clean' writes its have revision of them, which is older than the workspace's.</item>
		/// <item>Files open in Perforce at the last sync that aren't now: reverted or submitted.</item>
		/// </list>
		/// The whole workspace is checked if Perforce wrote files at revisions newer than any changelist UGS synced to (P4V's Get Latest, which
		/// may have changed other files too), or can't say, and otherwise when a check is due (<see cref="LoreCheck.IsDue"/>): on every sync if
		/// checks are quick, and for large workspaces only on a timer if one is set.
		/// </summary>
		/// <param name="session">Lore session for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="root">Workspace root</param>
		/// <param name="perforceWrote">Read-only files the sync found changed, that weren't open at the last sync</param>
		/// <param name="plan">What the sync changed</param>
		/// <param name="syncStart">Where the volume's change journal was before the sync changed anything, or null if it has none</param>
		/// <param name="getOpenedPaths">Returns the files open in Perforce, or null if Perforce couldn't be asked</param>
		/// <param name="hasNewerInPerforce">Whether Perforce has any of the given files at a revision newer than any changelist UGS synced
		/// to, other than the workspace's own submits (null if it can't say). Without it, any file Perforce wrote calls for a full check.</param>
		/// <param name="trace">Trace scope of the transfer</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		static async Task<IReadOnlyList<string>> CheckWorkspaceAsync(LoreSession session, ProjectInfo project, DirectoryReference root, IReadOnlyList<string> perforceWrote, IReadOnlyList<LoreDiffEntry> plan, LoreJournalPosition? syncStart, Func<CancellationToken, Task<HashSet<string>?>> getOpenedPaths, Func<IReadOnlyList<string>, CancellationToken, Task<bool?>>? hasNewerInPerforce, PerfTraceScope trace, ILogger logger, CancellationToken cancellationToken)
		{
			HashSet<string> synced = new HashSet<string>(plan.Select(x => x.Path).Concat(plan.Where(x => x.FromPath != null).Select(x => x.FromPath!)), StringComparer.OrdinalIgnoreCase);
			HashSet<string> deleted = new HashSet<string>(plan.Where(x => x.Kind == LoreChangeKind.Deleted).Select(x => x.Path).Concat(plan.Where(x => x.FromPath != null).Select(x => x.FromPath!)), StringComparer.OrdinalIgnoreCase);

			// The files changed since the last sync, straight from the volume's change journal when it still holds that point: whoever changed
			// them (P4V's Get Latest, a revert, 'p4 clean', a submit), only those can need putting back
			Stopwatch checkTimer = Stopwatch.StartNew();
			LoreDriftedFiles drifted = LoreDriftedFiles.Load(project.DataFolder);
			HashSet<string>? journalChanged = null;
			LoreJournalPosition? lastSyncEnd = LoreDriftedFiles.LoadJournalPosition(project.DataFolder);
			if (lastSyncEnd != null && syncStart != null)
			{
				// The journal holds every change on the volume, read at about 10 MB of records a second: after a long gap or a busy volume
				// the files Lore changed are quicker to check
				long journalBytes = syncStart.Value.Usn - lastSyncEnd.Value.Usn;
				if (journalBytes > MaxChangeJournalBytes)
				{
					logger.LogInformation("Lore: the disk's change journal since the last sync is {Size:n0} MB; checking the files Lore changed instead.", journalBytes / (1024 * 1024));
				}
				else
				{
					using PerfTraceScope traceJournal = PerfTrace.Phase("lore_change_journal", ("bytes", journalBytes));
					journalChanged = LoreChangeJournal.FindChanged(root, lastSyncEnd.Value, syncStart.Value, readOnlyOnly: !session.Settings.AllWrite);
					traceJournal.Set("changed", journalChanged?.Count ?? -1);
				}
			}

			List<string> candidates;
			HashSet<string> openedAtLastSync = LorePerforceSync.LoadOpenedAtLastSync(project.DataFolder);
			if (journalChanged != null)
			{
				// Files Perforce can have written: in the view, there, and read-only (any, with allwrite); writable ones are the user's
				FileReference viewFile = GetViewFile(root);
				LoreViewMatcher? matcher = FileReference.Exists(viewFile) ? new LoreViewMatcher(await FileReference.ReadAllLinesAsync(viewFile, CancellationToken.None)) : null;
				candidates = journalChanged
					.Where(x => !synced.Contains(x) && !x.StartsWith(".lore/", StringComparison.OrdinalIgnoreCase) && !x.StartsWith(".ugs/", StringComparison.OrdinalIgnoreCase) && (matcher == null || matcher.Matches(x)))
					.Where(x => FileReference.Exists(FileReference.Combine(root, x)) && (session.Settings.AllWrite || IsReadOnly(FileReference.Combine(root, x))))
					.ToList();
				trace.Set("journal_candidates", candidates.Count);
			}
			else
			{
				// Without the journal: the files Lore changed since the takeover that changed again since UGS last saw them (the ones a revert
				// or 'p4 clean' writes stale content to), and the files that were open at the last sync and aren't now
				using (PerfTraceScope traceDrifted = PerfTrace.Phase("lore_drifted_files", ("files", drifted.Count)))
				{
					candidates = drifted.FindChanged(root, synced);
					traceDrifted.Set("changed", candidates.Count);
				}
				if (openedAtLastSync.Count > 0)
				{
					HashSet<string>? openedNow = await getOpenedPaths(cancellationToken);
					if (openedNow != null)
					{
						List<string> closed = openedAtLastSync.Where(x => !openedNow.Contains(x) && !synced.Contains(x)).ToList();
						trace.Set("closed_files", closed.Count);
						candidates = candidates.Concat(closed).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
					}
				}
			}
			HashSet<string> deletedBySync = drifted.GetDeletedBySync(candidates);

			// Without the journal, a full check if Perforce synced files beyond UGS's changelists (they may include files nothing else
			// points at), or can't say. With it, every change is known.
			bool perforceSynced = false;
			if (journalChanged == null)
			{
				List<string> written = perforceWrote.Concat(candidates.Where(x => !openedAtLastSync.Contains(x) && IsReadOnly(FileReference.Combine(root, x)))).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
				if (written.Count > 0)
				{
					bool? newer = (hasNewerInPerforce == null) ? null : await hasNewerInPerforce(written, cancellationToken);
					perforceSynced = newer != false;
					trace.Set("perforce_newer", newer?.ToString() ?? "unknown");
				}
			}
			LoreCheckState? state = LoreCheckState.Load(project.DataFolder);
			bool fullCheck = perforceSynced || LoreCheck.IsDue(state, DateTime.UtcNow, session.Settings.FullCheckIntervalHours);
			logger.LogInformation("Lore: {Count:N0} files may have changed outside UGS since the last sync (found from {Source} in {Time:n1}s){Full}.", candidates.Count, (journalChanged != null) ? "the disk's change journal" : "the files Lore changed and the files open at the last sync", checkTimer.Elapsed.TotalSeconds, perforceSynced ? "; Perforce wrote newer revisions, so every file is checked" : fullCheck ? "; a full check is due" : "");

			IReadOnlyList<string> putBack = Array.Empty<string>();

			// Files the check didn't verify (it failed, or couldn't say which files are open) keep their old record, so the next check finds them again
			bool checkFailed = false;
			HashSet<string> notVerified = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			try
			{
				if (fullCheck)
				{
					if (perforceSynced || state == null || TimeSpan.FromSeconds(state.LastSeconds) >= LoreCheck.QuickCheckTime)
					{
						logger.LogInformation("Lore: checking the workspace for files Perforce changed outside UGS (Lore reads every file's timestamp: about a minute for a large workspace)...");
					}
					LoreCheckResult check = await LoreCheck.RunAsync(session, root, true, getOpenedPaths, logger, cancellationToken, deletedBySync: deletedBySync, onPutBack: paths => OnPutBack(project, paths, session.Target.Change), onPutBackFailed: paths => LoreHavePending.RemoveProvisional(project.DataFolder, paths));
					LoreCheckState.Record(project.DataFolder, check.Duration);
					trace.Set("check_seconds", check.Duration.TotalSeconds);
					trace.Set("check_repaired", check.NotEdited.Count + check.Extra.Count);
					putBack = check.Repaired ? check.NotEdited.Concat(check.Extra).ToList() : Array.Empty<string>();
					if (check.ContentSkipped)
					{
						notVerified.UnionWith(check.NotEdited);
						notVerified.UnionWith(check.Extra);
					}
				}
				else if (candidates.Count > 0)
				{
					LoreCheckResult check = await LoreCheck.RunAsync(session, root, true, getOpenedPaths, logger, cancellationToken, onlyPaths: candidates, deletedBySync: deletedBySync, onPutBack: paths => OnPutBack(project, paths, session.Target.Change), onPutBackFailed: paths => LoreHavePending.RemoveProvisional(project.DataFolder, paths));
					trace.Set("checked_files", candidates.Count);
					trace.Set("check_repaired", check.NotEdited.Count + check.Extra.Count);
					putBack = check.Repaired ? check.NotEdited.Concat(check.Extra).ToList() : Array.Empty<string>();
					if (check.ContentSkipped)
					{
						notVerified.UnionWith(check.NotEdited);
						notVerified.UnionWith(check.Extra);
					}
				}
			}
			catch (LoreException ex)
			{
				checkFailed = true;
				logger.LogWarning("Lore: couldn't check the workspace for files Perforce changed outside UGS ({Message}); 'ugs lore-check -Repair' does it.", ex.Message);
			}

			// Batch files Perforce wrote with the revision's content (eg. a revert, with LF on share) go back to CRLF; put-back ones already have
			List<string> batchCandidates = candidates.Where(LoreLineEndings.IsBatchFile).Except(putBack, StringComparer.OrdinalIgnoreCase).ToList();
			if (batchCandidates.Count > 0)
			{
				try
				{
					HashSet<string> unmodified = await session.Workspace.GetUnmodifiedPathsAsync(batchCandidates, session.Target.Signature, cancellationToken);
					LoreLineEndings.ConvertBatchFilesToCrlf(root, batchCandidates.Where(unmodified.Contains), logger, cancellationToken);
				}
				catch (LoreException ex)
				{
					logger.LogDebug("Lore: couldn't check the batch files Perforce changed ({Message}); they keep their line endings until the next check.", ex.Message);
				}
			}

			// The record follows the files as they are now
			// The record follows the files as they are now. It only grows, so once it's large (eg. after a stream switch and back) it's cut back
			// to the files that differ from the takeover revision (a Lore diff) and those whose have revision UGS moved.
			using (PerfTrace.Phase("lore_drifted_record", ("files", synced.Count + candidates.Count)))
			{
				drifted.Update(root, synced, deleted);
				drifted.Refresh(root, checkFailed ? Array.Empty<string>() : candidates.Where(x => !notVerified.Contains(x)));
				drifted.NoteChange(session.Target.Change);
			}
			LoreDriftedFiles.SaveJournalPosition(project.DataFolder, LoreChangeJournal.GetPosition(root));
			if (ShouldPruneDrifted(drifted) && session.Settings.TakeoverRevision != null && !session.Settings.IsOnOtherStreamThanClient)
			{
				using PerfTraceScope tracePrune = PerfTrace.Phase("lore_drifted_prune", ("files", drifted.Count));
				try
				{
					HashSet<string> keep = LoreDriftedFiles.LoadHaveMoved(project.DataFolder);
					if (session.Target.Signature != session.Settings.TakeoverRevision)
					{
						foreach (LoreDiffEntry entry in await session.Workspace.DiffRevisionsAsync(session.Settings.TakeoverRevision, session.Target.Signature, cancellationToken))
						{
							keep.Add(entry.Path);
							if (entry.FromPath != null)
							{
								keep.Add(entry.FromPath);
							}
						}
					}
					drifted.RetainOnly(keep);
					tracePrune.Set("kept", drifted.Count);
				}
				catch (LoreException ex)
				{
					logger.LogDebug("Lore: couldn't diff the takeover revision to trim the record of changed files ({Message})", ex.Message);
				}
			}
			drifted.Save(project.DataFolder);
			return putBack;
		}

		/// <summary>
		/// How a sync treats a file Lore found modified locally
		/// </summary>
		enum LocalChange
		{
			/// <summary>Open in Perforce: never overwritten</summary>
			Opened,

			/// <summary>Read-only or missing, so not an edit: overwritten without asking, as Perforce does</summary>
			NotEdited,

			/// <summary>Writable and modified without being open: the user is asked whether to overwrite it</summary>
			Edited,

			/// <summary>Of a type Perforce keeps writable (+w): overwritten without asking, as Perforce's sync does, and left writable</summary>
			AlwaysWritable,
		}

		/// <summary>
		/// Whether a file has the read-only attribute (false if it doesn't exist)
		/// </summary>
		public static bool IsReadOnly(FileReference file)
		{
			FileAttributes? attributes = GetAttributesIfExists(file);
			return attributes != null && (attributes.Value & FileAttributes.ReadOnly) != 0;
		}

		/// <summary>
		/// Gets the attributes of a file or directory, or null if it doesn't exist. Other errors throw, as from File.GetAttributes.
		/// </summary>
		static FileAttributes? GetAttributesIfExists(FileReference file)
		{
			// FileInfo reads a missing path as -1 rather than throwing (unlike File.GetAttributes), which matters when restoring attributes
			// after a failed sync walks thousands of files Lore never wrote
			FileAttributes attributes = new FileInfo(file.FullName).Attributes;
			return ((int)attributes == -1) ? null : attributes;
		}

		/// <summary>
		/// Puts files moved aside during a sync back in place, and deletes again the kept files that were deleted. Files put back are
		/// removed from the journal; the ones that couldn't be stay in it, for the next sync to try again.
		/// </summary>
		static void RestoreKept(Dictionary<FileReference, FileReference?> kept, LoreKeptJournal journal, DirectoryReference root, ILogger logger)
		{
			foreach ((FileReference file, FileReference? keptFile) in kept)
			{
				try
				{
					if (keptFile == null)
					{
						FileUtils.ForceDeleteFile(file);
					}
					else
					{
						DirectoryReference.CreateDirectory(file.Directory);
						SetReadOnly(file, false);
						FileReference.Copy(keptFile, file, true);
						FileUtils.ForceDeleteFile(keptFile);
					}
					journal.Files.Remove(file.MakeRelativeTo(root).Replace('\\', '/'));
				}
				catch (Exception ex)
				{
					logger.LogError(ex, "Couldn't restore {File}; your copy is in {KeptFile}.", file, keptFile?.FullName ?? "(none: the file was deleted)");
				}
			}
		}

		/// <summary>
		/// Whether a sync that Lore had started writing for, and that isn't running, wasn't rolled back (eg. it was killed): the files it wrote
		/// aren't described by the instance until the next sync rolls them back (<see cref="RecoverInterruptedSyncsAsync"/>)
		/// </summary>
		public static bool HasUnfinishedTransfer(ProjectInfo project)
		{
			DirectoryReference keptRoot = DirectoryReference.Combine(project.DataFolder, "lore-kept");
			return DirectoryReference.Exists(keptRoot) && DirectoryReference.EnumerateDirectories(keptRoot)
				.Select(x => FileReference.Combine(x, LoreKeptJournal.FileName))
				.Any(x => FileReference.Exists(x) && !s_activeJournals.ContainsKey(x.FullName) && (LoreKeptJournal.Load(x)?.LoreStarted ?? false));
		}

		/// <summary>
		/// Closes a sync's journal once its attributes are restored: deleted if every kept file went back and nothing Lore wrote is left to
		/// roll back, otherwise left for the next sync to finish
		/// </summary>
		static void CloseJournal(LoreKeptJournal journal, FileReference journalFile)
		{
			journal.ReadOnlyAfter.Clear();
			if (journal.Files.Count == 0 && !journal.LoreStarted)
			{
				FileUtils.ForceDeleteFile(journalFile);
				DeleteIfNoFiles(journalFile.Directory);
			}
			else
			{
				journal.Save(journalFile);
			}
			s_activeJournals.TryRemove(journalFile.FullName, out _);
		}

		/// <summary>
		/// Runs an action when disposed: a finally block for the rest of a method, which a crash still skips
		/// </summary>
		sealed class DeferredAction : IDisposable
		{
			readonly Action _action;

			public DeferredAction(Action action) => _action = action;

			public void Dispose() => _action();
		}

		/// <summary>
		/// Journals of the syncs running in this process. A journal this process wrote that isn't in here was left by one of its earlier
		/// syncs (eg. files that couldn't be put back), so the next sync tries again.
		/// </summary>
		static readonly ConcurrentDictionary<string, byte> s_activeJournals = new ConcurrentDictionary<string, byte>(StringComparer.OrdinalIgnoreCase);

		/// <summary>
		/// Deletes a folder of kept copies once none are left in it
		/// </summary>
		static void DeleteIfNoFiles(DirectoryReference dir)
		{
			try
			{
				if (DirectoryReference.Exists(dir) && !DirectoryReference.EnumerateFiles(dir, "*", SearchOption.AllDirectories).Any())
				{
					DirectoryReference.Delete(dir, true);
				}
			}
			catch (IOException)
			{
			}
		}

		static bool HasSameContent(FileReference first, FileReference second)
		{
			return first.ToFileInfo().Length == second.ToFileInfo().Length && FileReference.ReadAllBytes(first).AsSpan().SequenceEqual(FileReference.ReadAllBytes(second));
		}

		/// <summary>
		/// For the safety tests only: whether UGS_LORE_FAULT names this behaviour (eg. "skip:lore_code_search", so Perforce finds the last
		/// code change, as when the search in the mirror's history gives up)
		/// </summary>
		internal static bool IsFault(string name)
		{
			bool isFault = String.Equals(Environment.GetEnvironmentVariable("UGS_LORE_FAULT"), name, StringComparison.OrdinalIgnoreCase);
			if (isFault)
			{
				Console.Error.WriteLine($"UGS_LORE_FAULT: {name}");
			}
			return isFault;
		}

		/// <summary>
		/// For the safety tests of interrupted syncs only: if UGS_LORE_FAULT names this point, stops the process dead, as a crash or power
		/// loss would (no cleanup runs); "cancel:[point]" cancels the sync there instead, as the user can, "fail:[point]" fails as a Lore
		/// command can, and "denied:[point]" fails as Lore does on a file it can't write.
		/// </summary>
		internal static void FaultPoint(string name)
		{
			string? fault = Environment.GetEnvironmentVariable("UGS_LORE_FAULT");
			if (String.Equals(fault, name, StringComparison.OrdinalIgnoreCase))
			{
				Console.Error.WriteLine($"UGS_LORE_FAULT: stopping at {name}");
				Process.GetCurrentProcess().Kill();
			}
			else if (String.Equals(fault, "cancel:" + name, StringComparison.OrdinalIgnoreCase))
			{
				throw new OperationCanceledException($"UGS_LORE_FAULT: cancelled at {name}");
			}
			else if (String.Equals(fault, "fail:" + name, StringComparison.OrdinalIgnoreCase))
			{
				throw new LoreException(new LoreCommandResult(name, 1, 0, $"UGS_LORE_FAULT: failed at {name}", TimeSpan.Zero, 0));
			}
			else if (String.Equals(fault, "denied:" + name, StringComparison.OrdinalIgnoreCase))
			{
				throw new LoreException(new LoreCommandResult(name, 1, 0, $"UGS_LORE_FAULT: Access is denied. (os error 5) at {name}", TimeSpan.Zero, 0));
			}
		}

		/// <summary>
		/// For the safety tests only: with UGS_LORE_FAULT=hold:[workspace path], holds that file open from just before Lore starts writing,
		/// as another program can, so Lore stops part-way through its writes
		/// </summary>
		static void HoldFileFault(DirectoryReference root)
		{
			string? fault = Environment.GetEnvironmentVariable("UGS_LORE_FAULT");
			if (fault != null && fault.StartsWith("hold:", StringComparison.OrdinalIgnoreCase) && s_heldFile == null)
			{
				Console.Error.WriteLine($"UGS_LORE_FAULT: holding {fault.Substring(5)} open");
				s_heldFile = new FileStream(FileReference.Combine(root, fault.Substring(5)).FullName, FileMode.Open, FileAccess.Read, FileShare.Read);
			}
		}

		static FileStream? s_heldFile;

		/// <summary>
		/// Undoes what an unfinished Lore sync did to the workspace, back to the instance's revision. Lore records the new revision only once
		/// it has written everything, so files it changed before stopping aren't described by the instance (and a sync back to its revision
		/// would find nothing to do). Files with the target revision's content are reset, files the target deletes (or changes) that are
		/// missing are restored, and files the target adds that have its content are deleted. Files that differ from both revisions may be
		/// the user's, and kept files are the user's: both are left alone. Returns the number of files rolled back.
		/// </summary>
		static async Task<int> RollBackAsync(LoreCli workspace, DirectoryReference root, LoreKeptJournal journal, bool allWrite, ILogger logger, CancellationToken cancellationToken)
		{
			if (!journal.LoreStarted || journal.TargetRevision == null || journal.Planned.Count == 0)
			{
				return 0;
			}

			// The instance at the target means Lore finished: the sync stopped after it, and there's nothing of Lore's to undo (resetting
			// the files the target deletes would bring them back)
			if ((await workspace.GetStateAsync(cancellationToken)).Revision == journal.TargetRevision)
			{
				return 0;
			}

			List<string> paths = journal.Planned.Keys.Where(x => !journal.Files.ContainsKey(x)).ToList();
			HashSet<string> existing = new HashSet<string>(paths.Where(x => FileReference.Exists(FileReference.Combine(root, x))), StringComparer.OrdinalIgnoreCase);
			HashSet<string> changed = await FindChangedAsync(workspace, root, existing.ToList(), cancellationToken);
			HashSet<string> targetContent = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (IReadOnlyList<string> batch in changed.Batch(LoreCheck.BatchSize))
			{
				targetContent.UnionWith(await workspace.GetUnmodifiedPathsAsync(batch, journal.TargetRevision, cancellationToken));
			}

			List<string> reset = new List<string>();
			List<string> delete = new List<string>();
			foreach (string path in paths)
			{
				char kind = journal.Planned[path];
				if (!existing.Contains(path))
				{
					if (kind == 'D' || kind == 'M')
					{
						reset.Add(path);
					}
				}
				else if (targetContent.Contains(path))
				{
					if (kind == 'A' || kind == 'a')
					{
						delete.Add(path);
					}
					else
					{
						reset.Add(path);
					}
				}
			}
			if (reset.Count == 0 && delete.Count == 0)
			{
				return 0;
			}

			// Lore can't replace read-only files
			List<FileReference> resetFiles = reset.Select(x => FileReference.Combine(root, x)).ToList();
			foreach (FileReference file in resetFiles)
			{
				SetReadOnly(file, false);
			}
			if (reset.Count > 0)
			{
				await workspace.ResetAsync(reset, null, false, cancellationToken);
			}
			if (!allWrite)
			{
				foreach (FileReference file in resetFiles)
				{
					SetReadOnly(file, true);
				}
			}
			foreach (string path in delete)
			{
				FileUtils.ForceDeleteFile(FileReference.Combine(root, path));
			}
			logger.LogInformation("Lore: rolled back {Count} files an unfinished sync had changed ({Reset} back at the workspace's revision, {Deleted} it had added deleted): {Files}", reset.Count + delete.Count, reset.Count, delete.Count, LoreCheck.Summarize(reset.Concat(delete)));
			return reset.Count + delete.Count;
		}

		/// <summary>
		/// Files (workspace-relative, existing) that another program holds open so that Lore couldn't replace or delete them (eg. the editor,
		/// a viewer). A file found in use is tried again a few times, as virus scanners hold files briefly.
		/// </summary>
		public static List<string> FindFilesInUse(DirectoryReference root, IEnumerable<string> paths)
		{
			static bool IsInUse(string fullPath)
			{
				try
				{
					using FileStream stream = new FileStream(fullPath, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
					return false;
				}
				catch (IOException ex) when ((ex.HResult & 0xFFFF) is 32 or 33)
				{
					return true;
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					return false;
				}
			}

			ConcurrentBag<string> inUse = new ConcurrentBag<string>();
			Parallel.ForEach(paths, new ParallelOptions { MaxDegreeOfParallelism = ReadOnlyThreads }, path =>
			{
				string fullPath = FileReference.Combine(root, path).FullName;
				if (File.Exists(fullPath) && IsInUse(fullPath))
				{
					inUse.Add(path);
				}
			});

			List<string> stillInUse = new List<string>();
			foreach (string path in inUse.OrderBy(x => x, StringComparer.OrdinalIgnoreCase))
			{
				bool busy = true;
				for (int attempt = 0; attempt < 3 && busy; attempt++)
				{
					Thread.Sleep(500);
					busy = IsInUse(FileReference.Combine(root, path).FullName);
				}
				if (busy)
				{
					stillInUse.Add(path);
				}
			}
			return stillInUse;
		}

		/// <summary>
		/// Plans up to this size are checked for files in use before Lore starts (opening each file takes a few microseconds, in parallel)
		/// </summary>
		const int MaxFilesToCheckInUse = 200000;

		/// <summary>
		/// Which of the given files (workspace-relative, existing) differ from the instance's revision. A few are scanned by name; many are
		/// found with one scan of the view's folders, which is quicker than hundreds of Lore commands.
		/// </summary>
		static async Task<HashSet<string>> FindChangedAsync(LoreCli workspace, DirectoryReference root, IReadOnlyList<string> paths, CancellationToken cancellationToken)
		{
			HashSet<string> changed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			if (paths.Count == 0)
			{
				return changed;
			}
			List<IReadOnlyList<string>?> scans = new List<IReadOnlyList<string>?>();
			if (paths.Count <= 1000)
			{
				scans.AddRange(LorePerforceSync.SplitIntoBatches(paths, 200));
			}
			else
			{
				FileReference viewFile = GetViewFile(root);
				scans.Add(FileReference.Exists(viewFile) ? LoreCheck.GetScanPaths(root, await FileReference.ReadAllLinesAsync(viewFile, cancellationToken)) : null);
			}
			HashSet<string> wanted = new HashSet<string>(paths, StringComparer.OrdinalIgnoreCase);
			foreach (IReadOnlyList<string>? scan in scans)
			{
				foreach (LoreStatusEntry entry in await workspace.ScanAsync(scan, cancellationToken))
				{
					if (entry.IsFile && entry.Action != LoreStatusEntry.Missing && wanted.Contains(entry.Path))
					{
						changed.Add(entry.Path);
					}
				}
			}
			return changed;
		}

		/// <summary>
		/// Finishes syncs that were interrupted after moving the user's files aside (their journal's process is gone): puts each kept copy
		/// back, unless the workspace file was changed since (then the copy stays where it is, with a warning on every sync until the user
		/// deals with it). Returns the number of files put back.
		/// </summary>
		public static async Task<int> RecoverInterruptedSyncsAsync(LoreCli workspace, ProjectInfo project, DirectoryReference root, bool allWrite, Func<CancellationToken, Task<HashSet<string>?>> getOpenedPaths, ILogger logger, CancellationToken cancellationToken)
		{
			DirectoryReference keptRoot = DirectoryReference.Combine(project.DataFolder, "lore-kept");
			if (!DirectoryReference.Exists(keptRoot))
			{
				return 0;
			}

			int numRestored = 0;
			foreach (DirectoryReference dir in DirectoryReference.EnumerateDirectories(keptRoot))
			{
				FileReference journalFile = FileReference.Combine(dir, LoreKeptJournal.FileName);
				LoreKeptJournal? journal = FileReference.Exists(journalFile) ? LoreKeptJournal.Load(journalFile) : null;
				if (journal == null || (journal.Files.Count == 0 && journal.ReadOnlyAfter.Count == 0 && !journal.LoreStarted) || s_activeJournals.ContainsKey(journalFile.FullName) || (journal.ProcessId != Environment.ProcessId && journal.IsOwnerRunning()))
				{
					// Nothing to do, or still in use by a sync in this or another process
					continue;
				}

				// Files Lore changed before the sync stopped go back to the instance's revision
				if (journal.LoreStarted)
				{
					await RollBackAsync(workspace, root, journal, allWrite, logger, cancellationToken);
					journal.LoreStarted = false;
					journal.Save(journalFile);
				}

				// Files Lore says differ from its revision were changed after the interruption (or, for kept files, never overwritten)
				List<string> existing = journal.Files.Keys.Concat(journal.ReadOnlyAfter.Where(x => !LoreSync.IsReadOnly(FileReference.Combine(root, x))))
					.Distinct(StringComparer.OrdinalIgnoreCase).Where(x => FileReference.Exists(FileReference.Combine(root, x))).ToList();
				HashSet<string> changed = await FindChangedAsync(workspace, root, existing, cancellationToken);

				// Files the sync made writable or wrote, left writable by the interruption: read-only again if they still have Lore's content.
				// A file that changed since may be the user's edit, and a file opened since must stay writable, as Perforce leaves it.
				int numReadOnly = 0;
				List<string> writableAfter = journal.ReadOnlyAfter.Where(x => !journal.Files.ContainsKey(x) && FileReference.Exists(FileReference.Combine(root, x)) && !IsReadOnly(FileReference.Combine(root, x))).ToList();

				// Files that differ from the instance's revision but have the interrupted sync's target content were written by Lore before the
				// interruption (the instance's revision only moves once Lore finishes)
				HashSet<string> writtenByLore = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
				if (journal.TargetRevision != null)
				{
					foreach (IReadOnlyList<string> batch in writableAfter.Where(x => changed.Contains(x)).Batch(LoreCheck.BatchSize))
					{
						writtenByLore.UnionWith(await workspace.GetUnmodifiedPathsAsync(batch, journal.TargetRevision, cancellationToken));
					}
				}
				List<string> toReadOnly = writableAfter.Where(x => !changed.Contains(x) || writtenByLore.Contains(x)).ToList();
				HashSet<string>? openedPaths = (toReadOnly.Count > 0) ? await getOpenedPaths(cancellationToken) : null;
				if (toReadOnly.Count > 0 && openedPaths == null)
				{
					logger.LogWarning("Lore: {Count} files an interrupted sync left writable stay writable, as Perforce couldn't say which are open.", toReadOnly.Count);
				}
				foreach (string path in toReadOnly.Where(x => openedPaths != null && !openedPaths.Contains(x)))
				{
					if (SetReadOnly(FileReference.Combine(root, path), true))
					{
						numReadOnly++;
					}
				}
				if (numReadOnly > 0)
				{
					logger.LogInformation("Lore: made {Count} files read-only again, left writable by an interrupted sync.", numReadOnly);
				}
				if (toReadOnly.Count == 0 || openedPaths != null)
				{
					journal.ReadOnlyAfter.Clear();
				}

				foreach ((string path, string? copy) in journal.Files.ToList())
				{
					FileReference file = FileReference.Combine(root, path);
					FileReference? keptFile = (copy == null) ? null : FileReference.Combine(dir, copy);
					if (keptFile != null && !FileReference.Exists(keptFile))
					{
						journal.Files.Remove(path);
					}
					else if (keptFile != null && FileReference.Exists(file) && HasSameContent(file, keptFile))
					{
						// Never overwritten
						FileUtils.ForceDeleteFile(keptFile);
						journal.Files.Remove(path);
					}
					else if (changed.Contains(path))
					{
						logger.LogWarning("Lore: a sync was interrupted after setting your version of {Path} aside, and the file has changed since, so it wasn't put back. Your version is in {KeptFile}.", path, keptFile?.FullName ?? "(none: you had deleted the file)");
					}
					else
					{
						if (keptFile == null)
						{
							FileUtils.ForceDeleteFile(file);
						}
						else
						{
							DirectoryReference.CreateDirectory(file.Directory);
							SetReadOnly(file, false);
							FileReference.Copy(keptFile, file, true);
							FileUtils.ForceDeleteFile(keptFile);
						}
						journal.Files.Remove(path);
						numRestored++;
						logger.LogInformation("Lore: put back your version of {Path}, set aside by an interrupted sync.", path);
					}
				}
				if (journal.Files.Count == 0 && journal.ReadOnlyAfter.Count == 0 && !journal.LoreStarted)
				{
					FileUtils.ForceDeleteFile(journalFile);
					DeleteIfNoFiles(dir);
				}
				else
				{
					journal.Save(journalFile);
				}
			}
			return numRestored;
		}

		/// <summary>
		/// Sets or clears the read-only attribute of a file, ignoring files that don't exist. Returns whether the attribute changed.
		/// </summary>
		public static bool SetReadOnly(FileReference file, bool readOnly)
		{
			FileAttributes? existing = GetAttributesIfExists(file);
			if (existing == null)
			{
				return false;
			}
			FileAttributes attributes = existing.Value;
			bool isReadOnly = (attributes & FileAttributes.ReadOnly) != 0;
			if (isReadOnly == readOnly)
			{
				return false;
			}
			try
			{
				File.SetAttributes(file.FullName, readOnly ? (attributes | FileAttributes.ReadOnly) : (attributes & ~FileAttributes.ReadOnly));
				return true;
			}
			catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException)
			{
				// Deleted since the check above
				return false;
			}
		}

		/// <summary>
		/// Splits sync paths (eg. "/Engine/...", "/Engine/Build/*", "/MyGame/MyGame.uproject") into the workspace-relative
		/// directories they cover entirely and the ones naming files in one directory, as <see cref="MakeWritable"/> takes them
		/// </summary>
		public static (List<string> Dirs, List<string> FilePatterns) SplitSyncPaths(IEnumerable<string> relativeSyncPaths)
		{
			List<string> dirs = relativeSyncPaths.Where(x => x.EndsWith("/...", StringComparison.Ordinal) && x.Length > 4).Select(x => x.Substring(1, x.Length - 5)).ToList();
			List<string> filePatterns = relativeSyncPaths.Where(x => !x.EndsWith("/...", StringComparison.Ordinal) && x.Trim('/').Contains('/', StringComparison.Ordinal)).ToList();
			return (dirs, filePatterns);
		}

		/// <summary>
		/// Work items for walking the sync paths' files: the root's own files, each first-level subdirectory of the given directories
		/// (enumerated in parallel), and the files the patterns name
		/// </summary>
		static List<(string Dir, bool Recursive, string Pattern)> GetSyncPathWorkItems(DirectoryReference root, IEnumerable<string> relativeDirs, IEnumerable<string>? relativeFilePatterns)
		{
			List<(string Dir, bool Recursive, string Pattern)> items = new List<(string, bool, string)> { (root.FullName, false, "*") };
			foreach (string relativeDir in relativeDirs)
			{
				string dir = Path.Combine(root.FullName, relativeDir.Trim('/').Replace('/', Path.DirectorySeparatorChar));
				if (Directory.Exists(dir))
				{
					items.Add((dir, false, "*"));
					items.AddRange(Directory.EnumerateDirectories(dir).Select(x => (x, true, "*")));
				}
			}
			foreach (string pattern in relativeFilePatterns ?? Array.Empty<string>())
			{
				string trimmed = pattern.Trim('/');
				int slash = trimmed.LastIndexOf('/');
				if (slash > 0)
				{
					string dir = Path.Combine(root.FullName, trimmed.Substring(0, slash).Replace('/', Path.DirectorySeparatorChar));
					string name = trimmed.Substring(slash + 1);
					if (Directory.Exists(dir) && name.Length > 0 && !name.Contains("...", StringComparison.Ordinal))
					{
						items.Add((dir, false, name));
					}
				}
			}
			return items;
		}

		/// <summary>
		/// Makes every read-only file under the given workspace-relative directories (and the root's own files, and the files matching the
		/// given patterns) writable, returning the files changed so <see cref="RestoreReadOnly"/> can put the attribute back. Used before
		/// Lore adopts a Perforce workspace: Lore replaces the files that differ, and leaves the ones it writes writable.
		/// </summary>
		/// <param name="root">Workspace root</param>
		/// <param name="relativeDirs">Directories to cover entirely</param>
		/// <param name="logger">Logger</param>
		/// <param name="relativeFilePatterns">Sync paths naming files rather than directory trees (eg. "/Engine/Build/*" or
		/// "/MyGame/MyGame.uproject"): the files in that directory matching the name, not below it</param>
		public static (List<string> MadeWritable, List<string> AlreadyWritable) MakeWritable(DirectoryReference root, IEnumerable<string> relativeDirs, ILogger logger, IEnumerable<string>? relativeFilePatterns = null)
		{
			Stopwatch timer = Stopwatch.StartNew();
			List<(string Dir, bool Recursive, string Pattern)> items = GetSyncPathWorkItems(root, relativeDirs, relativeFilePatterns);

			// One folder at a time, shared between the threads as they go (a workspace's files are uneven: a few folders hold most of them, so
			// splitting by top-level folder left one or two threads doing most of the work), and with the attributes the listing returns
			ConcurrentBag<string> allChanged = new ConcurrentBag<string>();
			ConcurrentBag<string> allWritable = new ConcurrentBag<string>();
			int visited = 0;
			WalkFolders(items, (file, attributes) =>
			{
				if ((attributes & FileAttributes.ReadOnly) != 0)
				{
					File.SetAttributes(file, attributes & ~FileAttributes.ReadOnly);
					allChanged.Add(file);
				}
				else
				{
					allWritable.Add(file);
				}
				if ((Interlocked.Increment(ref visited) % 1000000) == 0)
				{
					logger.LogInformation("  checked {Visited:N0} files ({Time:n0}s)", visited, timer.Elapsed.TotalSeconds);
				}
			});
			logger.LogInformation("Made {Changed:N0} of {Visited:N0} files writable in {Time:n1}s ({Writable:N0} already were).", allChanged.Count, visited, timer.Elapsed.TotalSeconds, allWritable.Count);
			return (allChanged.ToList(), allWritable.ToList());
		}

		/// <summary>
		/// Lists the files <see cref="MakeWritable"/> covers, split by the read-only attribute, without changing any
		/// </summary>
		public static (List<string> ReadOnly, List<string> Writable) ListByReadOnly(DirectoryReference root, IEnumerable<string> relativeDirs, ILogger logger, IEnumerable<string>? relativeFilePatterns = null)
		{
			Stopwatch timer = Stopwatch.StartNew();
			ConcurrentBag<string> readOnly = new ConcurrentBag<string>();
			ConcurrentBag<string> writable = new ConcurrentBag<string>();
			WalkFolders(GetSyncPathWorkItems(root, relativeDirs, relativeFilePatterns), (file, attributes) => (((attributes & FileAttributes.ReadOnly) != 0) ? readOnly : writable).Add(file));
			logger.LogInformation("Listed {Count:N0} files in {Time:n1}s ({Writable:N0} writable).", readOnly.Count + writable.Count, timer.Elapsed.TotalSeconds, writable.Count);
			return (readOnly.ToList(), writable.ToList());
		}

		/// <summary>
		/// Which of the given files (full paths) are writable now; missing files are left out
		/// </summary>
		public static List<string> FindWritable(IReadOnlyCollection<string> files)
		{
			ConcurrentBag<string> writable = new ConcurrentBag<string>();
			Parallel.ForEach(files, new ParallelOptions { MaxDegreeOfParallelism = ReadOnlyThreads }, file =>
			{
				try
				{
					if ((File.GetAttributes(file) & (FileAttributes.ReadOnly | FileAttributes.Directory)) == 0)
					{
						writable.Add(file);
					}
				}
				catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException)
				{
				}
			});
			return writable.ToList();
		}

		/// <summary>
		/// Calls an action, on several threads, for every file of the given folders (recursive ones with their subfolders; the pattern filters
		/// file names), with the attributes the listing returns. Folders are shared out one at a time, so the threads stay busy however unevenly
		/// the files are spread. Reparse points are skipped, and folders that can't be read.
		/// </summary>
		static void WalkFolders(IEnumerable<(string Dir, bool Recursive, string Pattern)> items, Action<string, FileAttributes> onFile)
		{
			ConcurrentQueue<(string Dir, bool Recursive, string Pattern)> queue = new ConcurrentQueue<(string, bool, string)>(items);
			EnumerationOptions options = new EnumerationOptions { RecurseSubdirectories = false, AttributesToSkip = FileAttributes.ReparsePoint, IgnoreInaccessible = true };
			int busy = 0;
			Exception? failure = null;
			void Worker()
			{
				for (; ; )
				{
					// A thread counts as busy before it takes a folder, so the others don't stop while it may still queue subfolders
					Interlocked.Increment(ref busy);
					if (queue.TryDequeue(out (string Dir, bool Recursive, string Pattern) item))
					{
						try
						{
							bool matchAll = item.Pattern == "*";
							FileSystemEnumerable<(string Path, FileAttributes Attributes, bool IsDirectory)> entries = new FileSystemEnumerable<(string, FileAttributes, bool)>(item.Dir, (ref FileSystemEntry entry) => (entry.ToFullPath(), entry.Attributes, entry.IsDirectory), options);
							foreach ((string path, FileAttributes attributes, bool isDirectory) in entries)
							{
								if (isDirectory)
								{
									if (item.Recursive)
									{
										queue.Enqueue((path, true, "*"));
									}
								}
								else if (matchAll || FileSystemName.MatchesSimpleExpression(item.Pattern, Path.GetFileName(path), ignoreCase: true))
								{
									onFile(path, attributes);
								}
							}
						}
						catch (DirectoryNotFoundException)
						{
						}
						catch (Exception ex)
						{
							Interlocked.CompareExchange(ref failure, ex, null);
						}
						Interlocked.Decrement(ref busy);
					}
					else
					{
						Interlocked.Decrement(ref busy);
						if (queue.IsEmpty && Volatile.Read(ref busy) == 0)
						{
							return;
						}
						Thread.Sleep(1);
					}
					if (failure != null)
					{
						return;
					}
				}
			}
			Task[] workers = Enumerable.Range(0, ReadOnlyThreads).Select(x => Task.Factory.StartNew(Worker, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default)).ToArray();
			Task.WaitAll(workers);
			if (failure != null)
			{
				System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(failure).Throw();
			}
		}

		/// <summary>
		/// Sets the read-only attribute on files made writable by <see cref="MakeWritable"/>
		/// </summary>
		public static void RestoreReadOnly(IReadOnlyCollection<string> files)
		{
			Parallel.ForEach(files, new ParallelOptions { MaxDegreeOfParallelism = ReadOnlyThreads }, file =>
			{
				try
				{
					File.SetAttributes(file, File.GetAttributes(file) | FileAttributes.ReadOnly);
				}
				catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException)
				{
				}
			});
		}

		static LoreTransferResult Fail(PerfTraceScope trace, string result, string message)
		{
			trace.Set("result", result);
			trace.Set("reason", message);
			return new LoreTransferResult { Result = WorkspaceUpdateResult.FailedToSync, Reason = result, Message = message };
		}
	}
}
