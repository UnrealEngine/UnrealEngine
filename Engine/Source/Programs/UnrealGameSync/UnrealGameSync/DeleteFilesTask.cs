// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync
{
	/// <summary>
	/// Outcome of a clean: how many files/folders were actually removed, and the grouped failure message (null if everything
	/// succeeded). Reported even on a partial failure so the success summary can show what was cleaned.
	/// </summary>
	readonly struct DeleteFilesResult
	{
		public int DeletedFiles { get; }
		public int DeletedFolders { get; }
		public string? FailureMessage { get; }

		public DeleteFilesResult(int deletedFiles, int deletedFolders, string? failureMessage)
		{
			DeletedFiles = deletedFiles;
			DeletedFolders = deletedFolders;
			FailureMessage = failureMessage;
		}
	}

	static class DeleteFilesTask
	{
		public static async Task<DeleteFilesResult> RunAsync(IPerforceSettings perforceSettings, List<FileInfo> filesToSync, List<FileInfo> filesToRemoveFromWorkspace, List<FileInfo> filesToDelete, IReadOnlyList<(DirectoryInfo Directory, int FileCount, int FolderCount)> directoriesToDelete, ILogger logger, CancellationToken cancellationToken, IProgress<ProgressUpdate>? progress = null)
		{
			// Sync failures (rare, and a different shape) are collected here; file/folder delete failures are collected as
			// (path, reason) pairs so they can be grouped by reason in the final message.
			StringBuilder failMessage = new StringBuilder();
			List<(string Path, string Reason)> deleteFailures = new List<(string Path, string Reason)>();

			int deletedFiles = 0;
			int deletedFolders = 0;

			// The total counts are known up front, so report a determinate 0-1 fraction across all the stages. Updates are
			// throttled to roughly 100 reports so a large delete doesn't flood the UI thread with marshalled callbacks. Each
			// directory-to-delete is removed recursively, so weight it by the files/folders it contains.
			int totalWork = filesToSync.Count + filesToRemoveFromWorkspace.Count + filesToDelete.Count + directoriesToDelete.Sum(d => d.FileCount + d.FolderCount);
			int doneWork = 0;
			int reportEvery = Math.Max(1, totalWork / 100);

			void ReportProgress(string message, bool force)
			{
				if (progress != null && (force || (doneWork % reportEvery) == 0))
				{
					double? fraction = (totalWork > 0) ? Math.Min(1.0, (double)doneWork / totalWork) : (double?)null;
					progress.Report(new ProgressUpdate(message, fraction));
				}
			}

			// Runs a batched, forced p4 sync of each file at the given revision ("#have" to restore a file, "#0" to remove it from the
			// workspace and the have table). Returns how many files the server reported without an error.
			async Task<int> SyncFilesAsync(List<FileInfo> files, string revision, string verb)
			{
				int succeeded = 0;
				int stageStartWork = doneWork;

				// Do batches to avoid blowing out the RPC, 10K files take around 50 seconds to sync.
				const int BatchSize = 10_000;
				for (int startIndex = 0; startIndex < files.Count; startIndex += BatchSize)
				{
					logger.LogInformation("{Verb}: {StartIndex}/{Count}, percent {Percent}", verb, startIndex, files.Count,
						(int)Math.Round(100 * (float)startIndex / files.Count));

					int batchCount = Math.Min(BatchSize, files.Count - startIndex);
					List<FileInfo> batchFiles = files.GetRange(startIndex, batchCount);
					using IPerforceConnection perforce = await PerforceConnection.CreateAsync(perforceSettings, logger);
					List<string> revisionsToSync = new List<string>();
					foreach (FileInfo file in batchFiles)
					{
						revisionsToSync.Add(PerforceUtils.EscapePath(file.FullName) + revision);
					}

					// Enumerate the responses as they stream back (p4 sync emits one per file as it processes them) 
					// so the bar advances smoothly during the batch, rather than only jumping at batch boundaries.
					int syncedInBatch = 0;
					await foreach (PerforceResponse<SyncRecord> record in perforce.TrySyncAsync(SyncOptions.Force, revisionsToSync, cancellationToken))
					{
						if (record.Failed)
						{
							failMessage.Append(record.ToString());
						}
						else if (record.Info == null)
						{
							succeeded++;
						}

						syncedInBatch++;
						int syncedTotal = startIndex + Math.Min(syncedInBatch, batchCount);
						if (progress != null && (syncedTotal % reportEvery) == 0)
						{
							progress.Report(new ProgressUpdate(
								$"{verb} ({syncedTotal:N0} of {files.Count:N0})...",
								Math.Min(1.0, (double)(stageStartWork + syncedTotal) / totalWork)));
						}
					}

					// Reconcile against the known batch size (the server may not emit exactly one record per requested file).
					doneWork = stageStartWork + startIndex + batchCount;
					ReportProgress($"{verb} ({Math.Min(startIndex + batchCount, files.Count):N0} of {files.Count:N0})...", true);
				}
				return succeeded;
			}

			if (filesToSync.Count > 0)
			{
				await SyncFilesAsync(filesToSync, "#have", "Syncing files");
			}

			// Files the sync filter excludes are removed through Perforce rather than deleted, so they leave the have table too and
			// a later clean doesn't offer to sync them back. Forced, like the re-sync above, so locally modified copies are removed.
			if (filesToRemoveFromWorkspace.Count > 0)
			{
				deletedFiles += await SyncFilesAsync(filesToRemoveFromWorkspace, "#0", "Removing files excluded by the sync filter");
			}

			// Delete the files in parallel - they're independent I/O, so on an SSD this is much faster than one-at-a-time for
			// large file counts. Throttle progress reports to ~100 (by this stage's own count) so it advances visibly without
			// flooding the UI thread. The shared counters are updated with Interlocked, and failures collected under a lock.
			if (filesToDelete.Count > 0)
			{
				int fileReportEvery = Math.Max(1, filesToDelete.Count / 100);
				int processed = 0;
				object failuresLock = new object();
				ParallelOptions parallelOptions = new ParallelOptions
				{
					CancellationToken = cancellationToken,
					MaxDegreeOfParallelism = Math.Max(1, Environment.ProcessorCount),
				};

				Parallel.ForEach(filesToDelete, parallelOptions, fileToDelete =>
				{
					try
					{
						fileToDelete.IsReadOnly = false;
						fileToDelete.Delete();
						Interlocked.Increment(ref deletedFiles);
					}
					catch (Exception ex)
					{
						logger.LogWarning(ex, "Unable to delete {File}", fileToDelete.FullName);
						lock (failuresLock)
						{
							deleteFailures.Add((fileToDelete.FullName, DescribeReason(fileToDelete.FullName, ex)));
						}
					}

					Interlocked.Increment(ref doneWork);
					int done = Interlocked.Increment(ref processed);
					if (progress != null && (done == 1 || done == filesToDelete.Count || (done % fileReportEvery) == 0))
					{
						double? fraction = (totalWork > 0) ? Math.Min(1.0, (double)doneWork / totalWork) : (double?)null;
						progress.Report(new ProgressUpdate($"Deleting files ({done:N0} of {filesToDelete.Count:N0})...", fraction));
					}
				});
			}
			int dirReportEvery = Math.Max(1, directoriesToDelete.Count / 100);
			for (int idx = 0; idx < directoriesToDelete.Count; idx++)
			{
				ReportProgress($"Removing folders ({idx + 1:N0} of {directoriesToDelete.Count:N0})...", idx == 0 || idx == directoriesToDelete.Count - 1 || (idx % dirReportEvery) == 0);

				(DirectoryInfo directory, int fileCount, int folderCount) = directoriesToDelete[idx];
				try
				{
					// Remove the whole folder in one recursive call rather than deleting 
					// each file individually if we know we need to wipe the whole folder
					try
					{
						directory.Delete(true);
					}
					catch (UnauthorizedAccessException)
					{
						// Only pay the expense of clearing the read-only flag if necessary
						ClearReadOnlyAttributes(directory);
						directory.Delete(true);
					}
					deletedFiles += fileCount;
					deletedFolders += folderCount;
				}
				catch (Exception ex)
				{
					logger.LogWarning(ex, "Unable to delete {Directory}", directory.FullName);
					deleteFailures.Add((directory.FullName, DescribeReason(directory.FullName, ex)));
				}

				doneWork += fileCount + folderCount;
			}

			// Group the failed paths by their (de-duplicated) reason, so each reason is shown once as a heading with the
			// affected paths listed beneath it - far less verbose than repeating the reason on every line.
			StringBuilder message = new StringBuilder();
			foreach (IGrouping<string, (string Path, string Reason)> group in deleteFailures
				.GroupBy(failure => failure.Reason, StringComparer.OrdinalIgnoreCase)
				.OrderBy(g => g.Key, StringComparer.OrdinalIgnoreCase))
			{
				if (message.Length > 0)
				{
					message.AppendLine();
				}
				message.AppendLine(group.Key);
				foreach ((string Path, string Reason) failure in group)
				{
					message.Append("    ").AppendLine(failure.Path);
				}
			}

			// Sync failures have a different shape; append them as a trailing block.
			if (failMessage.Length > 0)
			{
				if (message.Length > 0)
				{
					message.AppendLine();
				}
				message.Append(failMessage);
			}

			return new DeleteFilesResult(deletedFiles, deletedFolders, (message.Length > 0) ? message.ToString() : null);
		}

		static void ClearReadOnlyAttributes(DirectoryInfo directory)
		{
			foreach (FileInfo file in directory.EnumerateFiles("*", SearchOption.AllDirectories))
			{
				if ((file.Attributes & FileAttributes.ReadOnly) != 0)
				{
					file.Attributes &= ~FileAttributes.ReadOnly;
				}
			}
		}

		// Turns an exception into a concise reason for grouping/display, with the path stripped out - IO error messages quote
		// the full path, which we already list, so this removes that repetition and lets identical errors group together.
		static string DescribeReason(string path, Exception ex)
		{
			string reason = ex.Message.Trim();
			reason = reason.Replace($"'{path}'", " ", StringComparison.OrdinalIgnoreCase);
			reason = reason.Replace(path, " ", StringComparison.OrdinalIgnoreCase);
			reason = String.Join(" ", reason.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries));
			reason = reason.Replace(" .", ".", StringComparison.Ordinal);
			return (reason.Length > 0) ? reason : "Could not be removed.";
		}
	}
}
