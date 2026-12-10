// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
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
	/// Thrown when a workspace can't be taken over by Lore as it is
	/// </summary>
	public sealed class LoreTakeoverException : LoreCommandException
	{
		/// <summary>
		/// Constructor
		/// </summary>
		public LoreTakeoverException(string message) : base(message)
		{
		}
	}

	/// <summary>
	/// What a takeover recorded about the workspace
	/// </summary>
	/// <param name="Change">Changelist the workspace was synced to (what Perforce's have table describes)</param>
	/// <param name="Revision">Lore revision Lore took the workspace over at</param>
	/// <param name="AllWrite">Whether the Perforce client leaves files writable</param>
	/// <param name="AfterInterruptedTakeover">Whether an earlier takeover of the workspace had been interrupted: the files it made writable
	/// still need their read-only attribute back (UGS's workspace check does it)</param>
	/// <param name="Files">Number of files under the workspace's sync paths</param>
	/// <param name="BackupChange">Pending changelist holding the backup shelf of the files that were open in Perforce, or 0 if none were</param>
	/// <param name="ConvertSeconds">Time spent converting line endings, for telemetry</param>
	/// <param name="AdoptSeconds">Time Lore spent taking the files over, for telemetry</param>
	public record class LoreTakeoverResult(int Change, LoreIndexEntry Revision, bool AllWrite, bool AfterInterruptedTakeover = false, int Files = 0, int BackupChange = 0, double ConvertSeconds = 0.0, double AdoptSeconds = 0.0);

	/// <summary>
	/// Lets Lore take over a workspace that Perforce has already synced, without downloading it again: clones the Lore revision mirroring
	/// the workspace's changelist into the workspace root, with the view generated from the sync filter. Lore keeps files whose content
	/// already matches (nothing is downloaded for them) and replaces files that differ, which includes every text file of a Windows
	/// workspace (Perforce writes CRLF, the mirror stores LF). Files open in Perforce are shelved in a new pending changelist as a backup,
	/// then kept as they are and open through the takeover. Tracked files that are writable without being open (local edits Perforce's
	/// noclobber protects) stop the takeover, because Lore would replace them.
	/// </summary>
	public static class LoreTakeover
	{
		// Workspace-relative paths of the version files UGS stamps after syncs (and leaves writable)
		static readonly string[] VersionFiles = new[] { WorkspaceUpdate.BuildVersionFileName, WorkspaceUpdate.VersionHeaderFileName, WorkspaceUpdate.ObjectVersionFileName }.Select(x => x.TrimStart('/')).ToArray();

		/// <summary>
		/// Takes over a workspace. The workspace must be synced to <paramref name="change"/> and have no Lore instance yet.
		/// </summary>
		/// <param name="project">Project in the workspace</param>
		/// <param name="perforce">Perforce connection for the workspace</param>
		/// <param name="change">Changelist the workspace is synced to</param>
		/// <param name="relativeSyncPaths">Sync paths, from WorkspaceUpdate.GetRelativeSyncPaths</param>
		/// <param name="syncFilter">Combined sync filter, as the sync uses it</param>
		/// <param name="options">Sync options (for the view)</param>
		/// <param name="settings">Lore settings for the workspace</param>
		/// <param name="replaceLocalEdits">Take over even if tracked files have local edits that aren't open in Perforce (they are replaced)</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="progress">Progress to update, if any</param>
		/// <param name="syncNewerFiles">Sync the files Perforce has at revisions newer than the takeover's back to it before Lore writes (a first
		/// switch from Perforce mode); false keeps Perforce's records as they are (a Lore workspace taken over again)</param>
		public static async Task<LoreTakeoverResult> TakeOverAsync(ProjectInfo project, IPerforceConnection perforce, int change, IReadOnlyList<string> relativeSyncPaths, IReadOnlyList<string> syncFilter, WorkspaceUpdateOptions options, LoreWorkspaceSettings settings, bool replaceLocalEdits, ILogger logger, CancellationToken cancellationToken, ProgressValue? progress = null, bool syncNewerFiles = true)
		{
			using PerfTraceScope trace = PerfTrace.Phase("lore_takeover", ("change", change));
			DirectoryReference root = project.LocalRootPath;
			double convertSeconds = 0.0;
			double adoptSeconds = 0.0;
			if (DirectoryReference.Exists(DirectoryReference.Combine(root, ".lore")))
			{
				throw new LoreTakeoverException($"{root} already has a Lore instance.");
			}
			if (change <= 0)
			{
				throw new LoreTakeoverException("The workspace is not synced to a single changelist; sync it first.");
			}

			List<OpenedRecord> opened = new List<OpenedRecord>();
			await foreach (PerforceResponse<OpenedRecord> response in perforce.TryOpenedAsync(OpenedOptions.None, FileSpecList.Any, cancellationToken))
			{
				ThrowIfFailed(response, "which files are open", "Nothing was changed");
				if (response.Succeeded && !String.IsNullOrEmpty(response.Data.ClientFile))
				{
					opened.Add(response.Data);
				}
			}
			List<string> openedPaths = opened.Select(x => LorePerforceSync.GetRelativePath(x.ClientFile!)).ToList();

			// A takeover interrupted (crash, kill) after Lore replaced files, or after making every file writable, leaves them writable. Its marker
			// is still there on the next attempt, which then explains why files look edited, and has the attributes repaired once it succeeds.
			FileReference marker = FileReference.Combine(project.DataFolder, "lore-takeover-started.txt");
			bool afterInterrupted = FileReference.Exists(marker);
			if (afterInterrupted)
			{
				logger.LogWarning("An earlier takeover of this workspace was interrupted ({Time}); the files it made writable are still writable.", FileReference.GetLastWriteTimeUtc(marker).ToLocalTime());
			}

			List<string> view = LoreSync.BuildView(relativeSyncPaths, syncFilter, options);

			FileReference executable = LoreCli.FindExecutable() ?? throw new LoreTakeoverException($"lore.exe was not found on the PATH; set {LoreCli.ExecutableEnvVarName} to its location.");
			LoreCli cli = new LoreCli(executable, null, logger);
			LoreAccessResult access = await LoreAccess.CheckAsync(cli, settings.Remote, cancellationToken);
			if (access.State != LoreAccessState.Ok)
			{
				throw new LoreTakeoverException(access.Message) { LoginRequired = access.State == LoreAccessState.NotAuthenticated || access.State == LoreAccessState.NotAuthorized };
			}

			DirectoryReference storeDir = LoreSync.GetSharedStoreDir(root, settings);
			LoreIndexEntry? resolved;
			try
			{
				await LoreSync.EnsureSharedStoreAsync(cli, storeDir, settings.Remote, cancellationToken);
				LoreRevisionIndex index = await LoreSync.OpenIndexAsync(cli, storeDir, settings, logger, cancellationToken, change);
				resolved = await LoreSync.ResolveChangeAsync(index, change, cancellationToken);
			}
			catch (LoreException ex)
			{
				throw new LoreTakeoverException(LoreAccess.DescribeFailure(ex, settings.Remote) ?? $"Unable to read the Lore mirror for CL {change}: {ex.Message}. Nothing was changed; try again.") { LoginRequired = LoreAccess.IsLoginFailure(ex) };
			}
			LoreIndexEntry target = resolved ?? throw new LoreTakeoverException($"No mirrored revision found for CL {change}.");
			logger.LogInformation("Workspace is at CL {Change}; Lore takes over at revision {Number} (CL {Mirrored}) with a {Lines}-line view.", change, target.Number, target.Change, view.Count);

			// Open files are shelved first, as a backup in Perforce, before anything on disk changes
			int backupChange = 0;
			if (opened.Count > 0)
			{
				logger.LogInformation("Shelving the {Count} open files as a backup...", opened.Count);
				progress?.Set($"Shelving the {opened.Count} open files as a backup...", 0.0f);
				backupChange = await ShelveOpenFilesAsync(perforce, project, opened, logger, cancellationToken);
			}

			// Lore's clone replaces read-only files (they come back writable), so the attributes are left as they are; a Lore that refuses
			// them gets every file made writable and is retried (below)
			bool allWrite = await LorePerforceSync.IsAllWriteClientAsync(perforce, cancellationToken);
			DirectoryReference.CreateDirectory(marker.Directory);
			await FileReference.WriteAllTextAsync(marker, $"Lore takeover started at {DateTime.UtcNow:O} (process {Environment.ProcessId}) at CL {change}.", cancellationToken);
			(List<string> dirs, List<string> filePatterns) = LoreSync.SplitSyncPaths(relativeSyncPaths);
			logger.LogInformation("Listing the workspace's files...");
			progress?.Set("Listing the workspace's files...", 0.0f);
			(List<string> readOnlyFiles, List<string> alreadyWritable) = LoreSync.ListByReadOnly(root, dirs, logger, filePatterns);
			List<string> madeWritable = new List<string>();
			bool lineEndingsChanged = false;
			bool tookOver = false;
			LoreHaveInfo? haveInfo = null;
			try
			{
				// Writable files that aren't open: local edits, unless Perforce keeps the file writable (+w). An allwrite client's files are all
				// writable, so there's nothing to tell apart.
				List<string> alwaysWritablePaths = new List<string>();
				List<string> trackedWritable = new List<string>();
				if (!allWrite)
				{
					HashSet<string> openedFullPaths = new HashSet<string>(openedPaths.Select(x => FileReference.Combine(root, x).FullName), StringComparer.OrdinalIgnoreCase);
					(List<string> localEdits, alwaysWritablePaths) = await FindLocalEditsAsync(perforce, project, root, view, alreadyWritable.Where(x => !openedFullPaths.Contains(x)).ToList(), logger, cancellationToken);
					if (localEdits.Count > 0 && !replaceLocalEdits)
					{
						throw new LoreTakeoverException(afterInterrupted
							? $"{localEdits.Count} tracked files are writable but not open in Perforce (eg. {localEdits[0]}). An earlier takeover was interrupted and made files writable, so these are probably its doing rather than edits: if you made no edits since, take over with -ReplaceLocalEdits (the read-only attributes are repaired afterwards)."
							: $"{localEdits.Count} tracked files are writable but not open in Perforce (local edits, eg. {localEdits[0]}). Lore would replace them: revert or reconcile them first, or take over anyway with -ReplaceLocalEdits.");
					}
					trackedWritable = localEdits;
				}

				// Open files keep their changes, and +w files stay as they are (a Perforce sync at the same changelist wouldn't touch them; a later
				// sync that changes one overwrites it, as in Perforce mode). Lore replaces every file that differs from its revision, so they're
				// copied aside first. So are the version files UGS stamped: rewritten, they'd get new timestamps (a rebuild) and stay writable.
				HashSet<string> alreadyWritableSet = new HashSet<string>(alreadyWritable, StringComparer.OrdinalIgnoreCase);
				List<string> stampedVersionFiles = VersionFiles.Where(x => !openedPaths.Contains(x, StringComparer.OrdinalIgnoreCase) && alreadyWritableSet.Contains(FileReference.Combine(root, x).FullName)).ToList();
				KeepOpenFiles(project, openedPaths, alwaysWritablePaths, stampedVersionFiles, logger);
				FaultPoint("takeover_kept_open");

				// Perforce wrote the text files with CRLF, and the mirror has LF: the client is set to LineEnd share (Perforce writes LF from now on)
				// and the files that were read-only are converted to LF in place, keeping their timestamps, so Lore finds them unchanged and writes
				// nothing (no rebuild, no download). A file the conversion leaves different is rewritten by Lore, as before.
				lineEndingsChanged = await LoreLineEndings.EnsureShareAsync(perforce, project, logger, cancellationToken);
				FaultPoint("takeover_line_endings_set");

				// After an interrupted takeover the client is on share already (recorded), but the conversion may not have finished: convert
				// again (files already LF are left as they are), and put the client's own setting back if this attempt fails too
				if (!lineEndingsChanged && afterInterrupted && LoreLineEndings.HasRecord(project))
				{
					logger.LogInformation("An earlier takeover set the client's line endings to share; converting the text files it may not have reached.");
					lineEndingsChanged = true;
				}
				if (lineEndingsChanged)
				{
					LoreViewMatcher matcher = new LoreViewMatcher(view);
					string rootPrefix = root.FullName.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
					List<string> readOnlyInView = readOnlyFiles.Where(x => x.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase) && matcher.Matches(x.Substring(rootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/'))).ToList();

					// After an interrupted takeover the files it made writable are writable still, so this one didn't: the tracked writable files
					// (which the takeover is replacing, with -ReplaceLocalEdits) are converted too. Untracked ones (build outputs) are left alone.
					if (afterInterrupted)
					{
						readOnlyInView.AddRange(trackedWritable);
					}
					haveInfo = await LorePerforceSync.TryGetHaveInfoAsync(perforce, project, syncNewerFiles ? target.Change : Int32.MaxValue, logger, cancellationToken);
					Stopwatch convertTimer = Stopwatch.StartNew();
					LoreLineEndings.ConvertToLf(project, readOnlyInView, progress, logger, cancellationToken, haveInfo?.NonBinary);
					convertSeconds = convertTimer.Elapsed.TotalSeconds;

					// Files Perforce keeps writable (+w) are converted too, which keeps Lore from downloading the ones that only differ in line
					// endings (on a full workspace, localization .po/.archive files and tools' configs: about 4.7 GB). They were copied aside
					// above, to be put back as they were after the takeover: their copies are converted as well, or the CRLF originals would come
					// back over the LF files Lore recorded, and a later sync changing one would find it modified. Recorded for switching back.
					if (alwaysWritablePaths.Count > 0)
					{
						List<string> convertedAlwaysWritable = LoreLineEndings.ConvertAlwaysWritableToLf(project, alwaysWritablePaths.Select(x => FileReference.Combine(root, x).FullName).ToList(), progress, logger, cancellationToken, haveInfo?.NonBinary);
						UpdateKeptOpenFiles(project, convertedAlwaysWritable);
					}
					FaultPoint("takeover_converted");
				}

				// Files P4V synced newer since UGS's last sync (or submitted from here) would get the takeover's content while Perforce kept the newer
				// revision, so a checkout and submit would undo the changes in between. Perforce syncs them back to the takeover's revision, content
				// and have record together (LF, the client is on share by now), so Lore finds them matching; files added since go, with their
				// records. Open, +w and stamped files keep P4V's content and record, as they're put back as they were; local edits
				// (-ReplaceLocalEdits) are replaced by Lore and only recorded.
				if (syncNewerFiles)
				{
					// The fstat above lists them when it ran; otherwise the newest changelist among the have revisions says whether there are any
					if (haveInfo == null)
					{
						PerforceResponseList<ChangesRecord> newest = await perforce.TryGetChangesAsync(ChangesOptions.None, 1, ChangeStatus.Submitted, new List<string> { $"{project.ClientRootPath}/...#have" }, cancellationToken);
						bool noneNewer = !newest.Any(x => !x.Succeeded && x.Error != null && x.Error.Severity > PerforceSeverityCode.Warning) && !newest.Any(x => x.Succeeded && x.Data.Number > target.Change);
						if (!noneNewer)
						{
							haveInfo = await LorePerforceSync.TryGetHaveInfoAsync(perforce, project, target.Change, logger, cancellationToken) ?? throw new LoreTakeoverException($"Perforce couldn't say which files the workspace has at revisions newer than CL {target.Change}. Nothing was changed; try again.");
						}
					}
					LoreViewMatcher matcher = new LoreViewMatcher(view);
					HashSet<string> keptAsTheyAre = new HashSet<string>(openedPaths.Concat(alwaysWritablePaths).Concat(stampedVersionFiles), StringComparer.OrdinalIgnoreCase);
					HashSet<string> localEdits = new HashSet<string>(trackedWritable, StringComparer.OrdinalIgnoreCase);
					List<string> newer = (haveInfo?.Newer ?? new List<string>()).Where(x => matcher.Matches(x) && !keptAsTheyAre.Contains(x)).ToList();
					List<string> edited = newer.Where(x => localEdits.Contains(FileReference.Combine(root, x).FullName)).ToList();
					List<string> unedited = newer.Except(edited, StringComparer.OrdinalIgnoreCase).ToList();
					if (newer.Count > 0)
					{
						logger.LogInformation("{Count:N0} files are at revisions newer than CL {Change} in Perforce (P4V or a submit since the last sync, eg. {Example}); syncing them back to it before Lore takes over...", newer.Count, target.Change, newer[0]);
						progress?.Set($"Syncing {newer.Count:N0} files back to CL {target.Change}...", 0.0f);
						List<string> errors = await LorePerforceSync.SyncFilesAsync(perforce, project, unedited, target.Change, logger, cancellationToken);
						if (errors.Count > 0)
						{
							throw new LoreTakeoverException($"Perforce couldn't sync {errors.Count} of the {unedited.Count} files it has at newer revisions back to CL {target.Change} (eg. {errors[0]}). The files it did sync are at CL {target.Change} in Perforce and on disk; fix that one and try again.");
						}
						if (edited.Count > 0 && await LorePerforceSync.UpdateHaveTableAsync(perforce, project, edited, target.Change, null, logger, cancellationToken) > 0)
						{
							throw new LoreTakeoverException($"Perforce couldn't record the {edited.Count} edited files it has at newer revisions at CL {target.Change} (see the log); try again.");
						}
					}
					LoreSync.FaultPoint("takeover_newer_synced");
				}

				FileReference viewFile = FileReference.Combine(storeDir, "monitor", $"takeover-{Guid.NewGuid():N}.view");
				await FileReference.WriteAllTextAsync(viewFile, LoreViewBuilder.Format(view), cancellationToken);
				Stopwatch timer = Stopwatch.StartNew();
				Stopwatch reportTimer = Stopwatch.StartNew();
				logger.LogInformation("Lore is checking the workspace's files...");
				progress?.Set("Lore is checking the workspace's files...", 0.0f);
				Progress<LoreProgress> cloneProgress = new Progress<LoreProgress>(x =>
				{
					if (x.TotalFiles > 0)
					{
						progress?.Set((x.Files < x.TotalFiles) ? $"Lore is checking the workspace's files ({x.Files:N0} of {x.TotalFiles:N0})..." : "Lore is writing its record of the workspace...", (float)Math.Min(1.0, (double)x.Files / x.TotalFiles));
					}
					if (reportTimer.Elapsed > TimeSpan.FromSeconds(10))
					{
						reportTimer.Restart();
						logger.LogInformation("  {Files:N0}/{Total:N0} files checked, {Bytes:n1} MB downloaded ({Time:n0}s)", x.Files, x.TotalFiles, x.Bytes / (1024.0 * 1024.0), timer.Elapsed.TotalSeconds);
					}
				});
				// A new instance: batch files converted for an earlier one may not match its revision
				LoreLineEndings.ForgetCrlfBatchFiles(root);
				Stopwatch adoptTimer = Stopwatch.StartNew();
				try
				{
					for (bool retried = false; ; retried = true)
					{
						try
						{
							using (PerfTrace.Phase("lore_adopt", ("revision", target.Number)))
							{
								if (!retried)
								{
									LoreSync.FaultPoint("takeover_adopt");
								}
								await cli.CloneAsync(settings.Remote, root, viewFile, target.Signature, null, false, storeDir, cloneProgress, cancellationToken, replaceDifferent: true);
								if (!retried)
								{
									LoreSync.FaultPoint("takeover_adopt_done");
								}
							}
							break;
						}
						catch (LoreException ex)
						{
							DirectoryReference instanceDir = DirectoryReference.Combine(root, ".lore");
							if (DirectoryReference.Exists(instanceDir))
							{
								FileUtils.ForceDeleteDirectory(instanceDir);
							}
							string message = ex.Result.ErrorMessage ?? ex.Message;
							if (retried || allWrite || !message.Contains("os error 5", StringComparison.Ordinal))
							{
								throw new LoreTakeoverException($"Lore could not take over the workspace files: {message}");
							}
							logger.LogInformation("Lore couldn't replace a read-only file ({Message}); making the workspace's files writable and trying again...", message);
							progress?.Set("Making the workspace's files writable for Lore...", 0.0f);
							madeWritable = LoreSync.MakeWritable(root, dirs, logger, filePatterns).MadeWritable;
						}
					}
					adoptSeconds = adoptTimer.Elapsed.TotalSeconds;
					FaultPoint("takeover_cloned");
				}
				finally
				{
					FileUtils.ForceDeleteFile(viewFile);
				}
				logger.LogInformation("Lore took over {Root} in {Time:n1}s.", root, timer.Elapsed.TotalSeconds);
				tookOver = true;
				return new LoreTakeoverResult(change, target, allWrite, afterInterrupted, readOnlyFiles.Count + alreadyWritable.Count, backupChange, convertSeconds, adoptSeconds);
			}
			finally
			{
				RestoreKeptOpenFiles(project, logger);
				if (!allWrite)
				{
					// The files that were read-only and aren't now: the ones Lore replaced, and all of them if they were made writable
					logger.LogInformation("Making the files Lore replaced read-only again...");
					progress?.Set("Making the files Lore replaced read-only again...", 0.0f);
					Stopwatch readOnlyTimer = Stopwatch.StartNew();
					// After a retry, the files the first attempt replaced too (MakeWritable only lists the files that were still read-only)
					List<string> restore = (madeWritable.Count > 0) ? madeWritable.Union(LoreSync.FindWritable(readOnlyFiles), StringComparer.OrdinalIgnoreCase).ToList() : LoreSync.FindWritable(readOnlyFiles);
					using (PerfTrace.Phase("restore_read_only", ("files", restore.Count)))
					{
						LoreSync.RestoreReadOnly(restore);
					}
					logger.LogInformation("Made {Count:N0} files read-only again in {Time:n1}s.", restore.Count, readOnlyTimer.Elapsed.TotalSeconds);

					// Lore wrote batch files with the mirror's LF (open and +w ones were put back writable, as they were)
					if (tookOver)
					{
						LoreViewMatcher matcher = new LoreViewMatcher(view);
						string rootPrefix = root.FullName.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
						List<string> batchFiles = readOnlyFiles.Where(x => LoreLineEndings.IsBatchFile(x) && x.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase) && LoreSync.IsReadOnly(new FileReference(x))).Select(x => x.Substring(rootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/')).Where(matcher.Matches).ToList();
						try
						{
							LoreLineEndings.ConvertBatchFilesToCrlf(root, batchFiles, logger, CancellationToken.None);
							LoreLineEndings.NoteAllBatchFilesConverted(root);
						}
						catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
						{
							logger.LogWarning("Couldn't convert the batch files to CRLF ({Message}); the next sync does.", ex.Message);
						}
					}
				}
				// This attempt's own changes are undone (or done); an earlier interrupted attempt's are repaired after a successful takeover
				if (!afterInterrupted)
				{
					FileUtils.ForceDeleteFile(marker);
				}

				// A takeover that failed after changing the line endings leaves the workspace in Perforce mode: the client's own setting and the
				// files' CRLF line endings go back too
				if (lineEndingsChanged && !tookOver)
				{
					try
					{
						await LoreLineEndings.RestoreAsync(perforce, project, progress, logger, CancellationToken.None);
					}
					catch (Exception ex) when (ex is not OperationCanceledException)
					{
						logger.LogWarning("Couldn't put the workspace's line endings back after the failed takeover ({Message}); switching to Perforce mode puts them back.", ex.Message);
					}
				}
			}
		}

		static DirectoryReference GetKeptOpenFilesDir(ProjectInfo project) => DirectoryReference.Combine(project.DataFolder, "lore-takeover-open");

		static FileReference GetShelfJournalFile(ProjectInfo project) => FileReference.Combine(project.DataFolder, "lore-takeover-shelf.json");

		/// <summary>
		/// Where the files a takeover moved into its backup changelist came from
		/// </summary>
		sealed class ShelfJournal
		{
			public int Change { get; set; }
			public Dictionary<string, int> Files { get; set; } = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Shelves the files open in Perforce in a new pending changelist, as a backup before Lore takes the workspace over, and leaves them
		/// open in their own changelists. Perforce only shelves the files open in the changelist being shelved, so they're moved into it for
		/// the shelve and back; a journal lets the next 'ugs backend' put them back if this is interrupted. Returns the backup changelist.
		/// </summary>
		static async Task<int> ShelveOpenFilesAsync(IPerforceConnection perforce, ProjectInfo project, List<OpenedRecord> opened, ILogger logger, CancellationToken cancellationToken)
		{
			using PerfTraceScope trace = PerfTrace.Phase("lore_takeover_shelf", ("files", opened.Count));

			// Perforce can't shelve a file with a resolve pending
			List<string> depotFiles = opened.Select(x => x.DepotFile).ToList();
			List<string> unresolved = new List<string>();
			foreach (IReadOnlyList<string> batch in depotFiles.Batch(200))
			{
				await foreach (PerforceResponse<FStatRecord> response in perforce.TryFStatAsync(FStatOptions.OnlyUnresolved, batch.ToList(), cancellationToken))
				{
					if (response.Succeeded && response.Data.DepotFile != null)
					{
						unresolved.Add(response.Data.DepotFile);
					}
				}
			}
			if (unresolved.Count > 0)
			{
				throw new LoreTakeoverException($"{unresolved.Count} open files have a resolve pending (eg. {unresolved[0]}); resolve them first, so the files open in Perforce can be shelved as a backup before Lore takes over.");
			}

			ChangeRecord record = new ChangeRecord();
			record.Client = perforce.Settings.ClientName;
			record.Description = $"UGS backup: the {opened.Count} files open in {perforce.Settings.ClientName} when UGS switched the workspace to Lore mode ({DateTime.Now:yyyy-MM-dd HH:mm}). The files stay open in their own changelists; this shelf is a copy. Delete it once you no longer need it.";
			int backupChange = (await perforce.CreateChangeAsync(record, cancellationToken)).Number;
			trace.Set("change", backupChange);

			ShelfJournal journal = new ShelfJournal { Change = backupChange };
			foreach (OpenedRecord file in opened)
			{
				journal.Files[file.DepotFile] = file.Change;
			}
			FileReference journalFile = GetShelfJournalFile(project);
			DirectoryReference.CreateDirectory(journalFile.Directory);
			await FileReference.WriteAllBytesAsync(journalFile, System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(journal), CancellationToken.None);

			string? failure = null;
			try
			{
				PerforceResponseList<ReopenRecord> reopened = await perforce.CommandAsync<ReopenRecord>("reopen", new List<string> { $"-c{backupChange}" }, depotFiles, null, cancellationToken);
				failure = reopened.FirstOrDefault(x => !x.Succeeded && x.Error != null && x.Error.Generic != PerforceGenericCode.Empty)?.Error?.Data.ToString();
				FaultPoint("takeover_shelf_moved");
				if (failure == null)
				{
					PerforceResponseList<ShelveRecord> shelved = await perforce.TryShelveAsync(backupChange, ShelveOptions.None, depotFiles, cancellationToken);
					failure = shelved.FirstOrDefault(x => !x.Succeeded && x.Error != null && x.Error.Generic != PerforceGenericCode.Empty)?.Error?.Data.ToString();
				}
			}
			finally
			{
				await RestoreChangelistsAsync(perforce, journal, logger, cancellationToken);
				FileUtils.ForceDeleteFile(journalFile);
			}
			if (failure != null)
			{
				throw new LoreTakeoverException($"Couldn't shelve the files open in Perforce as a backup ({failure.Trim()}); nothing was changed apart from the empty changelist {backupChange}.");
			}

			DescribeRecord describe = await perforce.DescribeAsync(DescribeOptions.Shelved, -1, backupChange, cancellationToken);
			trace.Set("shelved", describe.Files.Count);
			if (describe.Files.Count < opened.Count)
			{
				throw new LoreTakeoverException($"Only {describe.Files.Count} of the {opened.Count} files open in Perforce were shelved in changelist {backupChange}; nothing on disk was changed.");
			}
			logger.LogInformation("The {Count} files open in Perforce are shelved in changelist {Change} as a backup; they stay open in their own changelists.", opened.Count, backupChange);
			return backupChange;
		}

		/// <summary>
		/// Moves the files a takeover put in its backup changelist back to the changelists they were open in
		/// </summary>
		static async Task RestoreChangelistsAsync(IPerforceConnection perforce, ShelfJournal journal, ILogger logger, CancellationToken cancellationToken)
		{
			foreach (IGrouping<int, string> group in journal.Files.Keys.GroupBy(x => journal.Files[x]))
			{
				string changeArgument = (group.Key > 0) ? $"-c{group.Key}" : "-cdefault";
				PerforceResponseList<ReopenRecord> reopened = await perforce.CommandAsync<ReopenRecord>("reopen", new List<string> { changeArgument }, group.ToList(), null, cancellationToken);
				foreach (PerforceResponse<ReopenRecord> response in reopened.Where(x => !x.Succeeded && x.Error != null && x.Error.Generic != PerforceGenericCode.Empty))
				{
					logger.LogWarning("Couldn't move a file back to its changelist from the takeover's backup changelist {Change}: {Error}", journal.Change, response.Error!.Data.ToString().Trim());
				}
			}
		}

		/// <summary>
		/// Puts files a takeover interrupted while shelving them back in their own changelists (see <see cref="ShelveOpenFilesAsync"/>)
		/// </summary>
		public static async Task RestoreShelvedChangelistsAsync(IPerforceConnection perforce, ProjectInfo project, ILogger logger, CancellationToken cancellationToken)
		{
			FileReference journalFile = GetShelfJournalFile(project);
			if (!FileReference.Exists(journalFile))
			{
				return;
			}
			ShelfJournal? journal = System.Text.Json.JsonSerializer.Deserialize<ShelfJournal>(await FileReference.ReadAllBytesAsync(journalFile, CancellationToken.None));
			if (journal != null)
			{
				journal.Files = new Dictionary<string, int>(journal.Files, StringComparer.OrdinalIgnoreCase);
				logger.LogInformation("An earlier takeover was interrupted while shelving the open files; moving them back from changelist {Change} to their own changelists.", journal.Change);
				await RestoreChangelistsAsync(perforce, journal, logger, cancellationToken);
			}
			FileUtils.ForceDeleteFile(journalFile);
		}

		/// <summary>
		/// Copies the files open in Perforce, and the writable files Perforce keeps writable (+w), aside before Lore takes the workspace over,
		/// with a journal of them (path to whether the file exists: files open for delete don't, and Lore would put them back). Written after
		/// the copies, so it never names a missing one.
		/// </summary>
		static void KeepOpenFiles(ProjectInfo project, IReadOnlyList<string> openedPaths, IReadOnlyList<string> alwaysWritablePaths, IReadOnlyList<string> versionFiles, ILogger logger)
		{
			if (openedPaths.Count == 0 && alwaysWritablePaths.Count == 0 && versionFiles.Count == 0)
			{
				return;
			}
			DirectoryReference keptDir = GetKeptOpenFilesDir(project);
			Dictionary<string, bool> files = new Dictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
			foreach (string path in openedPaths.Concat(alwaysWritablePaths).Concat(versionFiles))
			{
				FileReference file = FileReference.Combine(project.LocalRootPath, path);
				bool exists = FileReference.Exists(file);
				if (exists)
				{
					FileReference copy = FileReference.Combine(keptDir, "files", path);
					DirectoryReference.CreateDirectory(copy.Directory);
					if (FileReference.Exists(copy))
					{
						LoreSync.SetReadOnly(copy, false);
					}
					FileReference.Copy(file, copy, true);
				}
				files[path] = exists;
			}
			FileReference journal = FileReference.Combine(keptDir, "journal.json");
			FileReference tempJournal = new FileReference(journal.FullName + ".tmp");
			FileReference.WriteAllBytes(tempJournal, System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(files));
			FileReference.Move(tempJournal, journal, true);
			logger.LogInformation("{Opened} files are open in Perforce, {AlwaysWritable} writable by file type (+w) and {Version} version files UGS stamped; they stay as they are through the takeover (copies in {Dir} until it's done).", openedPaths.Count, alwaysWritablePaths.Count, versionFiles.Count, keptDir);
		}

		/// <summary>
		/// Copies files converted after <see cref="KeepOpenFiles"/> over their copies, so they're put back converted
		/// </summary>
		static void UpdateKeptOpenFiles(ProjectInfo project, IEnumerable<string> fullPaths)
		{
			DirectoryReference keptDir = GetKeptOpenFilesDir(project);
			foreach (string fullPath in fullPaths)
			{
				FileReference file = new FileReference(fullPath);
				FileReference copy = FileReference.Combine(keptDir, "files", file.MakeRelativeTo(project.LocalRootPath));
				if (FileReference.Exists(copy))
				{
					LoreSync.SetReadOnly(copy, false);
					FileReference.Copy(file, copy, true);
				}
			}
		}

		/// <summary>
		/// Puts back the files a takeover copied aside (<see cref="KeepOpenFiles"/>): the copies over whatever Lore wrote, and files open for
		/// delete deleted again. Runs when the takeover ends, however it ends, and before anything else if one was interrupted.
		/// </summary>
		public static void RestoreKeptOpenFiles(ProjectInfo project, ILogger logger)
		{
			DirectoryReference keptDir = GetKeptOpenFilesDir(project);
			FileReference journal = FileReference.Combine(keptDir, "journal.json");
			if (!FileReference.Exists(journal))
			{
				if (DirectoryReference.Exists(keptDir))
				{
					FileUtils.ForceDeleteDirectory(keptDir);
				}
				return;
			}
			Dictionary<string, bool> files = System.Text.Json.JsonSerializer.Deserialize<Dictionary<string, bool>>(FileReference.ReadAllBytes(journal)) ?? new Dictionary<string, bool>();
			foreach ((string path, bool exists) in files)
			{
				FileReference file = FileReference.Combine(project.LocalRootPath, path);
				if (exists)
				{
					FileReference copy = FileReference.Combine(keptDir, "files", path);
					DirectoryReference.CreateDirectory(file.Directory);
					if (FileReference.Exists(file))
					{
						LoreSync.SetReadOnly(file, false);
					}
					FileReference.Copy(copy, file, true);
				}
				else if (FileReference.Exists(file))
				{
					LoreSync.SetReadOnly(file, false);
					FileReference.Delete(file);
				}
			}
			FileUtils.ForceDeleteDirectory(keptDir);
			logger.LogInformation("The {Count} files kept through the takeover (open in Perforce, writable by file type, or stamped by UGS) are as they were before it.", files.Count);
		}

		/// <summary>
		/// Stops the takeover if Perforce couldn't answer one of its questions: a response worse than a warning (eg. an expired ticket, or
		/// too many rows scanned) leaves the answer incomplete, and taking it as "nothing open" or "not tracked" would let Lore's clone
		/// overwrite open or edited files. Warnings ("file(s) not opened", "not on client") are answers. Refuse rather than guess.
		/// </summary>
		internal static void ThrowIfFailed<T>(PerforceResponse<T> response, string what, string outcome) where T : class
		{
			PerforceError? error = response.Error;
			if (error != null && error.Severity > PerforceSeverityCode.Warning)
			{
				throw new LoreTakeoverException($"Perforce couldn't say {what} ({(error.Data ?? error.Generic.ToString()).Trim()}). {outcome}; check that you're logged in to Perforce (p4 login) and try again.");
			}
		}

		/// <summary>
		/// For the safety tests of interrupted takeovers only (see LoreSync's fault points): stops the process dead at the named point
		/// </summary>
		static void FaultPoint(string name)
		{
			if (String.Equals(Environment.GetEnvironmentVariable("UGS_LORE_FAULT"), name, StringComparison.OrdinalIgnoreCase))
			{
				Console.Error.WriteLine($"UGS_LORE_FAULT: stopping at {name}");
				System.Diagnostics.Process.GetCurrentProcess().Kill();
			}
		}

		/// <summary>
		/// Finds tracked files inside the view that are writable although nothing is open in Perforce: local edits (full paths), and the ones
		/// whose file type keeps them writable (+w, paths relative to the workspace root), which aren't edits
		/// </summary>
		static async Task<(List<string> LocalEdits, List<string> AlwaysWritable)> FindLocalEditsAsync(IPerforceConnection perforce, ProjectInfo project, DirectoryReference root, List<string> view, List<string> writableFiles, ILogger logger, CancellationToken cancellationToken)
		{
			using PerfTraceScope trace = PerfTrace.Phase("find_local_edits", ("writable", writableFiles.Count));
			LoreViewMatcher matcher = new LoreViewMatcher(view);
			string rootPrefix = root.FullName.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
			// UGS stamps the version files after syncs and leaves them writable; the sync's clobber check doesn't count them either
			HashSet<string> versionFiles = new HashSet<string>(VersionFiles, StringComparer.OrdinalIgnoreCase);
			List<string> candidates = writableFiles
				.Where(x => x.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase))
				.Where(x => !x.Contains(Path.DirectorySeparatorChar + ".lore" + Path.DirectorySeparatorChar, StringComparison.Ordinal) && !x.Contains(Path.DirectorySeparatorChar + ".ugs" + Path.DirectorySeparatorChar, StringComparison.Ordinal))
				.Where(x => matcher.Matches(x.Substring(rootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/')) && !versionFiles.Contains(x.Substring(rootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/')))
				.ToList();
			trace.Set("in_view", candidates.Count);

			List<string> tracked = new List<string>();
			foreach (IReadOnlyList<string> batch in candidates.Batch(1000))
			{
				await foreach (PerforceResponse<HaveRecord> response in perforce.TryHaveAsync(batch.Select(PerforceUtils.EscapePath).ToList(), cancellationToken))
				{
					// "not on client" is a warning: the writable file isn't tracked
					ThrowIfFailed(response, "which writable files it tracks", "Nothing on disk was changed (files open in Perforce stay shelved as a backup)");
					if (response.Succeeded && !String.IsNullOrEmpty(response.Data.Path))
					{
						tracked.Add(response.Data.Path);
					}
				}
			}
			trace.Set("tracked", tracked.Count);

			// Perforce keeps +w files writable (eg. binary+w tools a local build rewrites; a large game workspace can have hundreds), so being
			// writable doesn't make them edits. They're left out as the sync and the workspace check leave them out. If Perforce can't
			// say which they are, every writable file still counts, so the takeover refuses rather than guess.
			List<string> alwaysWritablePaths = new List<string>();
			if (tracked.Count > 0)
			{
				List<string?> relativePaths = tracked.Select(x => x.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase) ? x.Substring(rootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/') : null).ToList();
				HashSet<string>? alwaysWritable = await LorePerforceSync.TryGetAlwaysWritablePathsAsync(perforce, project, relativePaths.OfType<string>().ToList(), logger, cancellationToken);
				if (alwaysWritable != null && alwaysWritable.Count > 0)
				{
					List<string> edits = new List<string>();
					for (int idx = 0; idx < tracked.Count; idx++)
					{
						if (relativePaths[idx] != null && alwaysWritable.Contains(relativePaths[idx]!))
						{
							alwaysWritablePaths.Add(relativePaths[idx]!);
						}
						else
						{
							edits.Add(tracked[idx]);
						}
					}
					tracked = edits;
				}
			}
			trace.Set("always_writable", alwaysWritablePaths.Count);
			logger.LogInformation("{Writable:N0} writable files, {InView:N0} inside the view, {Tracked:N0} tracked by Perforce, {AlwaysWritable:N0} of them writable by file type (+w).", writableFiles.Count, candidates.Count, tracked.Count + alwaysWritablePaths.Count, alwaysWritablePaths.Count);
			return (tracked, alwaysWritablePaths);
		}
	}
}
