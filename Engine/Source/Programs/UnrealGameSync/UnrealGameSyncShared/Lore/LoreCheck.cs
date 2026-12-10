// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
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
	/// What comparing a Lore mode workspace with its Lore revision found
	/// </summary>
	public sealed class LoreCheckResult
	{
		/// <summary>
		/// Read-only files whose content differs from the revision. They aren't edits: Perforce wrote them outside UGS (P4V's Get Latest or
		/// Get Revision, or reverting a file, which restores Perforce's have revision). A repair puts them back at the revision.
		/// </summary>
		public List<string> NotEdited { get; } = new List<string>();

		/// <summary>
		/// Read-only files that aren't in the revision but are in the mirror: added by a Perforce sync outside UGS. A repair deletes them.
		/// </summary>
		public List<string> Extra { get; } = new List<string>();

		/// <summary>
		/// Modified files that are open in Perforce, or writable: the user's changes. Left alone.
		/// </summary>
		public List<string> Edited { get; } = new List<string>();

		/// <summary>
		/// Files of the revision that are missing from disk. Left alone, as Perforce's sync doesn't restore them either.
		/// </summary>
		public List<string> Missing { get; } = new List<string>();

		/// <summary>
		/// Whether Perforce could say which files are open. If not, read-only files are still taken as Perforce's, as a sync does.
		/// </summary>
		public bool OpenedKnown { get; set; } = true;

		/// <summary>
		/// Files open in Perforce while the workspace has another stream's files than the Perforce client's (after a Lore stream switch):
		/// submitting them would put that stream's content into the client's stream
		/// </summary>
		public List<string> OpenOnClientStream { get; } = new List<string>();

		/// <summary>
		/// Files of the revision that are unchanged and not open but writable, where Perforce keeps them read-only (left by an interrupted
		/// sync or takeover). An attribute repair makes them read-only again. Only filled in when attributes are checked.
		/// </summary>
		public List<string> Writable { get; } = new List<string>();

		/// <summary>
		/// Whether <see cref="NotEdited"/> and <see cref="Extra"/> were repaired
		/// </summary>
		public bool Repaired { get; set; }

		/// <summary>
		/// Whether the repair of <see cref="NotEdited"/> and <see cref="Extra"/> was skipped, because Perforce couldn't say which files are open: those
		/// files are as they were, neither put back nor known to be the user's
		/// </summary>
		public bool ContentSkipped { get; set; }

		/// <summary>
		/// Time taken
		/// </summary>
		public TimeSpan Duration { get; set; }

		/// <summary>
		/// Whether the workspace matches its revision, apart from the user's changes
		/// </summary>
		public bool IsConsistent => NotEdited.Count == 0 && Extra.Count == 0 && Writable.Count == 0;
	}

	/// <summary>
	/// When a workspace was last checked, and how long the check took (in the workspace's .ugs folder)
	/// </summary>
	public sealed class LoreCheckState
	{
		/// <summary>
		/// When the last check finished
		/// </summary>
		public DateTime LastCheckUtc { get; set; }

		/// <summary>
		/// How long it took
		/// </summary>
		public double LastSeconds { get; set; }

		/// <summary>
		/// Files in the workspace's view, as the takeover counted them (0 if not known, eg. taken over by an earlier build): what the
		/// workspace's checks cost doesn't swing with it, as a single check's time can (a busy disk, files to repair)
		/// </summary>
		public int Files { get; set; }

		static FileReference GetFile(DirectoryReference dataFolder) => FileReference.Combine(dataFolder, "lore-check.json");

		/// <summary>
		/// Records a check that just finished, keeping the workspace's file count
		/// </summary>
		public static void Record(DirectoryReference dataFolder, TimeSpan duration)
		{
			new LoreCheckState { LastCheckUtc = DateTime.UtcNow, LastSeconds = duration.TotalSeconds, Files = Load(dataFolder)?.Files ?? 0 }.Save(dataFolder);
		}

		/// <summary>
		/// Reads the state for a workspace, or null if it was never checked
		/// </summary>
		public static LoreCheckState? Load(DirectoryReference dataFolder)
		{
			FileReference file = GetFile(dataFolder);
			try
			{
				return FileReference.Exists(file) ? System.Text.Json.JsonSerializer.Deserialize<LoreCheckState>(FileReference.ReadAllBytes(file)) : null;
			}
			catch (System.Text.Json.JsonException)
			{
				return null;
			}
		}

		/// <summary>
		/// Saves the state for a workspace
		/// </summary>
		public void Save(DirectoryReference dataFolder)
		{
			DirectoryReference.CreateDirectory(dataFolder);
			FileReference file = GetFile(dataFolder);
			FileReference tempFile = new FileReference(file.FullName + ".tmp");
			FileReference.WriteAllBytes(tempFile, System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(this, new System.Text.Json.JsonSerializerOptions { WriteIndented = true }));
			FileReference.Move(tempFile, file, true);
		}
	}

	/// <summary>
	/// Finds, and optionally repairs, files Perforce changed outside UGS in a Lore mode workspace. A Lore sync only looks at the files it
	/// changes, so files Perforce writes outside UGS (P4V's Get Latest on a folder, Get Revision, reverting a file) otherwise stay as
	/// Perforce left them, where Perforce mode puts them back at the workspace's changelist on its next sync.
	/// </summary>
	public static class LoreCheck
	{
		/// <summary>
		/// Paths per Lore lookup ('lore file info'; a targets file, so there's no command-line limit). Each lookup is a Lore process, which
		/// costs about a second however few paths it gets, and 21,000 paths take Lore about 5 s: in batches of 200, checking a full
		/// workspace's 200,000+ writable files (mostly build outputs) took about 15 minutes.
		/// </summary>
		internal const int BatchSize = 5000;

		/// <summary>
		/// Checks that took less than this run on every sync
		/// </summary>
		public static readonly TimeSpan QuickCheckTime = TimeSpan.FromSeconds(5);

		/// <summary>
		/// Files a check reads a second, roughly (4.76 million in 57 s): estimates how long a workspace's first check would take
		/// </summary>
		const double FilesPerSecond = 80000.0;

		/// <summary>
		/// Roughly how long a check of a workspace with this many files takes
		/// </summary>
		public static double EstimateSeconds(int files) => files / FilesPerSecond;

		/// <summary>
		/// Whether a sync should check the whole workspace on its own account: on every sync if checks are quick. Slower checks (about a
		/// minute for five million files) only run on a timer if the workspace's settings ask for one (FullCheckIntervalHours); otherwise
		/// only when a sync finds Perforce synced files outside UGS. The files Perforce's reverts and 'p4 clean' can change are checked on
		/// their own after every sync (<see cref="LoreDriftedFiles"/>), as are files that were open in Perforce and aren't any more.
		/// Without the change journal (see <see cref="LoreChangeJournal"/>) this check is how a sync finds what P4V wrote to files it doesn't
		/// change, so a workspace small enough for quick checks keeps them through a slow one (a busy disk, files to repair: up to three times
		/// the quick time): one slow check used to stop them for good, as only a full check updates the time.
		/// </summary>
		public static bool IsDue(LoreCheckState? state, DateTime utcNow, int intervalHours = 0)
		{
			if (state == null || TimeSpan.FromSeconds(state.LastSeconds) < QuickCheckTime)
			{
				return true;
			}
			bool smallWorkspace = state.Files > 0 && TimeSpan.FromSeconds(EstimateSeconds(state.Files)) < QuickCheckTime;
			if (smallWorkspace && TimeSpan.FromSeconds(state.LastSeconds) < QuickCheckTime * 3)
			{
				return true;
			}
			return intervalHours > 0 && utcNow - state.LastCheckUtc >= TimeSpan.FromHours(intervalHours);
		}

		/// <summary>
		/// Compares the workspace with its Lore revision. Lore reads every file's metadata for this (about a minute for a few million
		/// files), and the content of files whose timestamps changed.
		/// </summary>
		/// <param name="session">Lore session for the workspace; its instance is at the revision to compare with</param>
		/// <param name="root">Workspace root</param>
		/// <param name="repair">Whether to put the files Perforce changed back at the revision</param>
		/// <param name="getOpenedPaths">Returns the workspace-relative paths of the files open in Perforce, or null if Perforce couldn't be
		/// asked. Only called if read-only files differ from the revision.</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="getAlwaysWritablePaths">If set, attributes are checked too: returns which of the given files Perforce keeps writable
		/// (+w types), or null if Perforce couldn't be asked</param>
		/// <param name="onlyPaths">If set, only these workspace-relative files are compared (eg. files that were open and aren't any more),
		/// rather than the whole view</param>
		/// <param name="deletedBySync">Files a sync deleted: if they're back, read-only and not open, Perforce put them back (its have table
		/// still has them), so they're removed again</param>
		/// <param name="onPutBack">Called with the files a repair is about to put back or delete, before any of them changes, so Perforce can
		/// be told their revision even if the repair doesn't finish (<see cref="LoreHavePending.RecordProvisional"/>)</param>
		/// <param name="onPutBackFailed">Called if the repair fails, with the files it was putting back that are still as Perforce left them
		/// (<see cref="LoreHavePending.RemoveProvisional"/>)</param>
		public static async Task<LoreCheckResult> RunAsync(LoreSession session, DirectoryReference root, bool repair, Func<CancellationToken, Task<HashSet<string>?>> getOpenedPaths, ILogger logger, CancellationToken cancellationToken, Func<IReadOnlyList<string>, CancellationToken, Task<HashSet<string>?>>? getAlwaysWritablePaths = null, IReadOnlyList<string>? onlyPaths = null, ISet<string>? deletedBySync = null, Action<IReadOnlyList<string>>? onPutBack = null, Action<IReadOnlyList<string>>? onPutBackFailed = null)
		{
			using PerfTraceScope trace = PerfTrace.Phase("lore_check", ("repair", repair));
			Stopwatch timer = Stopwatch.StartNew();
			LoreCheckResult result = new LoreCheckResult();

			if (session.Settings.IsOnOtherStreamThanClient)
			{
				HashSet<string>? opened = await getOpenedPaths(cancellationToken);
				if (opened != null)
				{
					result.OpenOnClientStream.AddRange(opened.OrderBy(x => x, StringComparer.OrdinalIgnoreCase));
				}
			}

			FileReference viewFile = LoreSync.GetViewFile(root);
			List<string>? scanPaths = (onlyPaths != null) ? onlyPaths.Where(x => FileReference.Exists(FileReference.Combine(root, x))).ToList() : FileReference.Exists(viewFile) ? GetScanPaths(root, await FileReference.ReadAllLinesAsync(viewFile, cancellationToken)) : null;
			trace.Set("scan_paths", scanPaths?.Count ?? -1);
			List<LoreStatusEntry> entries = (scanPaths?.Count == 0) ? new List<LoreStatusEntry>() : await session.Workspace.ScanAsync(scanPaths, cancellationToken);

			// Batch files UGS put back to CRLF (LoreLineEndings) aren't changes
			HashSet<string> crlfBatchFiles = LoreLineEndings.GetUnchangedCrlfBatchFiles(root, entries.Where(x => x.IsFile && x.Action == LoreStatusEntry.Modified).Select(x => x.Path));
			entries.RemoveAll(x => crlfBatchFiles.Contains(x.Path));

			// Perforce keeps the files that aren't open read-only, and the user can't edit a read-only file in place: read-only files that
			// differ from the revision are Perforce's. Writable ones are the user's (with allwrite, every file is writable).
			bool allWrite = session.Settings.AllWrite;
			List<string> readOnlyModified = new List<string>();
			List<string> readOnlyUntracked = new List<string>();
			foreach (LoreStatusEntry entry in entries.Where(x => x.IsFile))
			{
				bool readOnly = !allWrite && LoreSync.IsReadOnly(FileReference.Combine(root, entry.Path));
				switch (entry.Action)
				{
					case LoreStatusEntry.Modified:
						(readOnly ? readOnlyModified : result.Edited).Add(entry.Path);
						break;
					case LoreStatusEntry.Untracked:
						if (readOnly)
						{
							readOnlyUntracked.Add(entry.Path);
						}
						break;
					case LoreStatusEntry.Missing:
						result.Missing.Add(entry.Path);
						break;
				}
			}

			// Files open in Perforce are the user's, whatever their attributes
			if (readOnlyModified.Count > 0 || readOnlyUntracked.Count > 0)
			{
				HashSet<string>? openedPaths = await getOpenedPaths(cancellationToken);
				if (openedPaths == null)
				{
					result.OpenedKnown = false;
				}
				else
				{
					result.Edited.AddRange(readOnlyModified.Where(x => openedPaths.Contains(x)));
					readOnlyModified.RemoveAll(x => openedPaths.Contains(x));
					readOnlyUntracked.RemoveAll(x => openedPaths.Contains(x));
				}
			}
			result.NotEdited.AddRange(readOnlyModified);

			// Read-only files the revision doesn't have are Perforce's if a sync deleted them, or if the depot has them (judged by the mirror's
			// latest revision). Build outputs and precompiled binaries aren't in it.
			if (deletedBySync != null)
			{
				result.Extra.AddRange(readOnlyUntracked.Where(x => deletedBySync.Contains(x)));
				readOnlyUntracked.RemoveAll(x => deletedBySync.Contains(x));
			}
			if (readOnlyUntracked.Count > 0 && session.Index.Newest != null)
			{
				foreach (IReadOnlyList<string> batch in readOnlyUntracked.Batch(BatchSize))
				{
					HashSet<string> existing = await session.Monitor.GetExistingPathsAsync(batch, session.Index.Newest.Value.Signature, cancellationToken);
					result.Extra.AddRange(batch.Where(x => existing.Contains(x)));
				}
			}

			// Attributes: files of the revision that are unchanged but writable, where Perforce keeps them read-only (not open, and not of a
			// type Perforce keeps writable). An interrupted sync or takeover can leave them so; Lore mode tells Perforce's writes from the
			// user's edits by the attribute, and Perforce mode would ask before overwriting them.
			if (getAlwaysWritablePaths != null && !allWrite)
			{
				HashSet<string> reported = new HashSet<string>(entries.Select(x => x.Path), StringComparer.OrdinalIgnoreCase);
				List<string> writable = FindWritableFiles(root, scanPaths).Where(x => !reported.Contains(x)).ToList();
				List<string> tracked = new List<string>();
				foreach (IReadOnlyList<string> batch in writable.Batch(BatchSize))
				{
					// Unchanged by Lore's hash, so files UGS rewrites (Build.version, outside the view) don't count
					HashSet<string> unmodified = await session.Workspace.GetUnmodifiedPathsAsync(batch, session.Target.Signature, cancellationToken);
					tracked.AddRange(batch.Where(x => unmodified.Contains(x)));
				}
				if (tracked.Count > 0)
				{
					HashSet<string>? openedPaths = await getOpenedPaths(cancellationToken);
					HashSet<string>? alwaysWritable = (openedPaths == null) ? null : await getAlwaysWritablePaths(tracked, cancellationToken);
					if (openedPaths == null || alwaysWritable == null)
					{
						logger.LogWarning("Lore check: {Count} unchanged files are writable, but Perforce couldn't say which are open or kept writable, so they're left as they are.", tracked.Count);
					}
					else
					{
						result.Writable.AddRange(tracked.Where(x => !openedPaths.Contains(x) && !alwaysWritable.Contains(x)));
					}
				}
				trace.Set("writable", result.Writable.Count);
			}

			bool attributesRepaired = false;
			if (repair && result.Writable.Count > 0)
			{
				foreach (string path in result.Writable)
				{
					LoreSync.SetReadOnly(FileReference.Combine(root, path), true);
				}
				attributesRepaired = true;
			}

			// Without the list of open files, the read-only files that differ were taken as Perforce's, but a file open in Perforce is the
			// user's, and resetting it would replace their edit: nothing is put back or deleted until Perforce can say. The check is then
			// not a repair, however many attributes it put right: the files that differ are still as they were, and the caller records
			// the repaired files' revision in Perforce
			bool contentSkipped = repair && !result.OpenedKnown && (result.NotEdited.Count > 0 || result.Extra.Count > 0);
			if (attributesRepaired && !contentSkipped)
			{
				result.Repaired = true;
			}
			result.ContentSkipped = contentSkipped;
			if (contentSkipped)
			{
				logger.LogWarning("Lore check: Perforce couldn't say which files are open, so the {Count} files that differ from the revision are left as they are (any of them may be open for edit); run the check again to put them back.", result.NotEdited.Count + result.Extra.Count);
			}
			else if (repair && (result.NotEdited.Count > 0 || result.Extra.Count > 0))
			{
				onPutBack?.Invoke(result.NotEdited.Concat(result.Extra).ToList());

				// Lore can't replace read-only files, so they're writable for the reset, and read-only again after it, as Perforce keeps them
				List<FileReference> files = result.NotEdited.Select(x => FileReference.Combine(root, x)).ToList();
				try
				{
					// Inside the try, so a failure partway through the attributes is rolled back like one of the reset
					foreach (FileReference file in files)
					{
						LoreSync.SetReadOnly(file, false);
					}
					LoreSync.FaultPoint("before_check_reset");
					await session.Workspace.ResetAsync(result.NotEdited, null, false, cancellationToken);
				}
				catch (Exception) when (onPutBackFailed != null)
				{
					onPutBackFailed(await FindNotPutBackAsync(session.Workspace, root, result.NotEdited, result.Extra, logger));
					throw;
				}
				finally
				{
					foreach (FileReference file in files)
					{
						LoreSync.SetReadOnly(file, true);
					}
				}
				LoreLineEndings.ConvertBatchFilesToCrlf(root, result.NotEdited, logger, cancellationToken);
				foreach (string path in result.Extra)
				{
					FileUtils.ForceDeleteFile(FileReference.Combine(root, path));
				}
				result.Repaired = true;
			}

			result.Duration = timer.Elapsed;
			trace.Set("entries", entries.Count);
			trace.Set("not_edited", result.NotEdited.Count);
			trace.Set("extra", result.Extra.Count);
			trace.Set("edited", result.Edited.Count);
			trace.Set("missing", result.Missing.Count);
			trace.Set("opened_known", result.OpenedKnown);
			if (!result.IsConsistent)
			{
				logger.LogInformation("Lore check: {NotEdited} files Perforce changed outside UGS and {Extra} files it added {Action} ({Time:n1}s): {Files}", result.NotEdited.Count, result.Extra.Count, result.Repaired ? "were put back at the workspace's revision" : "differ from the workspace's revision", timer.Elapsed.TotalSeconds, Summarize(result.NotEdited.Concat(result.Extra)));
			}
			return result;
		}

		/// <summary>
		/// The paths to scan for a view: the folders and files its include lines name, so Lore doesn't walk the parts of the repository the
		/// view leaves out (scanning the whole instance takes minutes with a narrow view, however few files it has). Returns null to scan
		/// the whole instance, when an include line can match at any depth or the paths don't fit on a command line.
		/// </summary>
		public static List<string>? GetScanPaths(DirectoryReference root, IEnumerable<string> view)
		{
			List<string> paths = new List<string>();
			foreach (string line in view.Select(x => x.Trim()).Where(x => x.StartsWith('!')))
			{
				string? prefix = LoreSync.GetViewLinePrefix(line);
				if (prefix == null)
				{
					return null;
				}
				if (prefix.Length > 0)
				{
					if (FileReference.Exists(FileReference.Combine(root, prefix)) || DirectoryReference.Exists(DirectoryReference.Combine(root, prefix)))
					{
						paths.Add(prefix);
					}
				}
				else if (line.Substring(1) == "/*")
				{
					// The files at the root (the folders there are only included by other lines)
					paths.AddRange(DirectoryReference.EnumerateFiles(root).Select(x => x.GetFileName()));
				}
				else
				{
					return null;
				}
			}

			// Paths inside others are scanned with them
			List<string> roots = new List<string>();
			foreach (string path in paths.Distinct(StringComparer.OrdinalIgnoreCase).OrderBy(x => x, StringComparer.OrdinalIgnoreCase))
			{
				if (!roots.Any(x => path.StartsWith(x + "/", StringComparison.OrdinalIgnoreCase)))
				{
					roots.Add(path);
				}
			}
			return (roots.Sum(x => x.Length + 3) > MaxCommandLineLength) ? null : roots;
		}

		const int MaxCommandLineLength = 24000;

		/// <summary>
		/// Workspace-relative paths of the writable files under the given paths (or the whole workspace apart from UGS's and Lore's own
		/// folders), read in parallel from the directory listings
		/// </summary>
		static List<string> FindWritableFiles(DirectoryReference root, IReadOnlyList<string>? paths)
		{
			List<(string Dir, bool Recursive)> items = new List<(string, bool)>();
			ConcurrentBag<string> writable = new ConcurrentBag<string>();
			void AddDirectory(string dir, bool skipMetadata)
			{
				items.Add((dir, false));
				items.AddRange(Directory.EnumerateDirectories(dir).Where(x => !skipMetadata || !IsMetadataDir(Path.GetFileName(x))).Select(x => (x, true)));
			}
			if (paths == null)
			{
				AddDirectory(root.FullName, true);
			}
			else
			{
				foreach (string path in paths)
				{
					string fullPath = Path.Combine(root.FullName, path.Replace('/', Path.DirectorySeparatorChar));
					if (Directory.Exists(fullPath))
					{
						AddDirectory(fullPath, false);
					}
					else if (File.Exists(fullPath) && (File.GetAttributes(fullPath) & FileAttributes.ReadOnly) == 0)
					{
						writable.Add(fullPath);
					}
				}
			}

			Parallel.ForEach(items, new ParallelOptions { MaxDegreeOfParallelism = 16 }, item =>
			{
				EnumerationOptions options = new EnumerationOptions { RecurseSubdirectories = item.Recursive, AttributesToSkip = FileAttributes.ReparsePoint };
				foreach (FileInfo file in new DirectoryInfo(item.Dir).EnumerateFiles("*", options))
				{
					if ((file.Attributes & FileAttributes.ReadOnly) == 0)
					{
						writable.Add(file.FullName);
					}
				}
			});
			return writable.Select(x => Path.GetRelativePath(root.FullName, x).Replace(Path.DirectorySeparatorChar, '/')).ToList();
		}

		/// <summary>
		/// After putting files back at the workspace's revision failed part-way: the files still as Perforce left them, whose provisional have
		/// revisions are wrong (<see cref="LoreHavePending.RemoveProvisional"/>). Files that were being reset count if Lore still reports them
		/// changed, or if they're missing; files that were being deleted count if they're still there. All of them count if Lore can't say.
		/// </summary>
		public static async Task<List<string>> FindNotPutBackAsync(LoreCli workspace, DirectoryReference root, IEnumerable<string> resetPaths, IEnumerable<string> deletePaths, ILogger logger)
		{
			List<string> notPutBack = deletePaths.Where(x => FileReference.Exists(FileReference.Combine(root, x))).ToList();
			List<string> existing = new List<string>();
			foreach (string path in resetPaths)
			{
				(FileReference.Exists(FileReference.Combine(root, path)) ? existing : notPutBack).Add(path);
			}
			if (existing.Count > 0)
			{
				try
				{
					// Not cancellable: this runs when a cancelled reset stops part-way, and only scans the files it was resetting
					HashSet<string> changed = new HashSet<string>((await workspace.ScanAsync(existing, CancellationToken.None)).Select(x => x.Path), StringComparer.OrdinalIgnoreCase);
					notPutBack.AddRange(existing.Where(x => changed.Contains(x)));
				}
				catch (LoreException ex)
				{
					logger.LogWarning("Lore: couldn't check which files were put back ({Message}); Perforce keeps the have revisions it wrote for all {Count} of them.", ex.Message, existing.Count);
					notPutBack.AddRange(existing);
				}
			}
			return notPutBack;
		}

		static bool IsMetadataDir(string name) => name.Equals(".lore", StringComparison.OrdinalIgnoreCase) || name.Equals(".ugs", StringComparison.OrdinalIgnoreCase) || name.Equals(".urc", StringComparison.OrdinalIgnoreCase);

		/// <summary>
		/// The first few paths of a list, for a log message
		/// </summary>
		public static string Summarize(IEnumerable<string> paths, int count = 5)
		{
			List<string> list = paths.Take(count + 1).ToList();
			return String.Join(", ", list.Take(count)) + ((list.Count > count) ? ", ..." : "");
		}
	}
}
