// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// Options for <see cref="LoreBackendSwitch.SwitchToLoreAsync"/>. Unset values come from the workspace's Lore settings, or the defaults.
	/// </summary>
	public sealed class LoreSwitchOptions
	{
		/// <summary>
		/// Repository URL of the mirror
		/// </summary>
		public string? Remote { get; set; }

		/// <summary>
		/// Lore branch to sync from, instead of the one mirroring the Perforce client's stream
		/// </summary>
		public string? Branch { get; set; }

		/// <summary>
		/// Shared store to use
		/// </summary>
		public string? Store { get; set; }

		/// <summary>
		/// Take over even if tracked files have local edits that aren't open in Perforce (Lore replaces them)
		/// </summary>
		public bool ReplaceLocalEdits { get; set; }
	}

	/// <summary>
	/// Outcome of switching a workspace's backend
	/// </summary>
	/// <param name="Message">Summary for the user</param>
	/// <param name="TookOver">Whether Lore took over the files on disk (rather than reusing the workspace's instance)</param>
	/// <param name="BackupChange">Pending changelist holding a shelved copy of the files that were open in Perforce, or 0</param>
	/// <param name="Change">Changelist the workspace is at in Lore mode</param>
	/// <param name="ChangeFromPerforce">Whether that changelist came from Perforce's have table, as UGS hadn't synced the workspace (the
	/// workspace's state has to record it)</param>
	/// <param name="Files">Number of files under the workspace's sync paths, for telemetry</param>
	/// <param name="ConvertSeconds">Time spent converting line endings, for telemetry</param>
	/// <param name="AdoptSeconds">Time Lore spent taking the files over, for telemetry</param>
	public record class LoreSwitchResult(string Message, bool TookOver = false, int BackupChange = 0, int Change = 0, bool ChangeFromPerforce = false, int Files = 0, double ConvertSeconds = 0.0, double AdoptSeconds = 0.0);

	/// <summary>
	/// What switching a workspace to Lore mode does (see <see cref="LoreBackendSwitch.PlanSwitchToLoreAsync"/>)
	/// </summary>
	public sealed class LoreSwitchPlan
	{
		/// <summary>
		/// Lore settings the workspace gets
		/// </summary>
		public LoreWorkspaceSettings Settings { get; }

		/// <summary>
		/// Changelist the workspace is synced to
		/// </summary>
		public int Change { get; }

		/// <summary>
		/// Whether the workspace is in Lore mode already
		/// </summary>
		public bool AlreadyLore { get; }

		/// <summary>
		/// Why Lore takes over the files on disk (it has no instance, or it doesn't match them), or null if the instance is reused
		/// </summary>
		public string? TakeOverReason { get; set; }

		/// <summary>
		/// Whether Lore takes over the files on disk
		/// </summary>
		public bool TakeOver => TakeOverReason != null;

		/// <summary>
		/// Whether <see cref="Change"/> came from Perforce's have table, as UGS hasn't synced the workspace
		/// </summary>
		public bool ChangeFromPerforce { get; init; }

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreSwitchPlan(LoreWorkspaceSettings settings, int change, bool alreadyLore)
		{
			Settings = settings;
			Change = change;
			AlreadyLore = alreadyLore;
		}
	}

	/// <summary>
	/// Switches a workspace between Perforce mode and Lore mode, for 'ugs backend' and the GUI. Coming from Lore mode, Perforce's have table
	/// is first brought in line with the files Lore changed; going to Lore mode, Lore takes over the files already on disk (no re-download)
	/// unless the workspace's instance still matches them. Problems the user has to sort out are thrown as <see cref="LoreTakeoverException"/>.
	/// </summary>
	public static class LoreBackendSwitch
	{
		/// <summary>
		/// Puts back what an interrupted takeover carried: the open files' changes, and their changelists if it stopped while shelving them.
		/// Whichever way the workspace goes next, this comes first.
		/// </summary>
		public static async Task RecoverInterruptedTakeoverAsync(IPerforceConnection? perforce, ProjectInfo project, ILogger logger, CancellationToken cancellationToken)
		{
			LoreTakeover.RestoreKeptOpenFiles(project, logger);
			if (perforce != null)
			{
				await LoreTakeover.RestoreShelvedChangelistsAsync(perforce, project, logger, cancellationToken);
			}
		}

		/// <summary>
		/// The Lore branch a takeover syncs from: the one mirroring the stream Perforce synced the files from. Lore settings left from an earlier
		/// time in Lore mode don't count: the workspace may have moved to another stream in Perforce mode since, and taking over another
		/// stream's files with this one's content would replace every file that differs.
		/// </summary>
		/// <param name="clientStream">Stream the Perforce client is on</param>
		/// <param name="explicitBranch">Branch asked for explicitly, if any</param>
		public static string GetTakeoverBranch(string clientStream, string? explicitBranch) => explicitBranch ?? LoreWorkspace.GetMirrorBranch(clientStream);

		/// <summary>
		/// Switches a workspace to Perforce mode. Coming from Lore mode, Perforce's have table is first brought in line with the files Lore
		/// changed, so Perforce knows what's on disk; the Lore instance is kept for switching back.
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="settings">The workspace's settings (saved)</param>
		/// <param name="change">Changelist the workspace is synced to</param>
		/// <param name="progress">Progress to update, if any</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public static Task<LoreSwitchResult> SwitchToPerforceAsync(IPerforceConnection perforce, ProjectInfo project, UserWorkspaceSettings settings, int change, ProgressValue? progress, ILogger logger, CancellationToken cancellationToken)
		{
			return WithTelemetryAsync("Lore_SwitchBack", perforce, project, settings, () => SwitchToPerforceCoreAsync(perforce, project, settings, change, progress, logger, cancellationToken));
		}

		/// <summary>
		/// Runs a switch, sending a telemetry event with its outcome and duration (no paths or messages)
		/// </summary>
		static async Task<LoreSwitchResult> WithTelemetryAsync(string eventName, IPerforceConnection perforce, ProjectInfo project, UserWorkspaceSettings settings, Func<Task<LoreSwitchResult>> switchAsync)
		{
			using TelemetryStopwatch telemetry = new TelemetryStopwatch(eventName, project.TelemetryProjectIdentifier);
			telemetry.AddData(new { MachineName = System.Net.Dns.GetHostName(), UserName = perforce.Settings.UserName, ClientName = perforce.Settings.ClientName });
			try
			{
				LoreSwitchResult result = await switchAsync();
				telemetry.AddData(new { LoreRemote = settings.Lore?.Remote, result.TookOver, result.Change, result.Files, result.ConvertSeconds, result.AdoptSeconds });
				telemetry.Stop("Succeeded");
				return result;
			}
			catch (OperationCanceledException)
			{
				telemetry.Stop("Cancelled");
				throw;
			}
			catch (Exception ex)
			{
				telemetry.AddData(new { Error = ex.GetType().Name });
				telemetry.Stop("Failed");
				throw;
			}
		}

		static async Task<LoreSwitchResult> SwitchToPerforceCoreAsync(IPerforceConnection perforce, ProjectInfo project, UserWorkspaceSettings settings, int change, ProgressValue? progress, ILogger logger, CancellationToken cancellationToken)
		{
			await RecoverInterruptedTakeoverAsync(perforce, project, logger, cancellationToken);

			if (settings.Backend == WorkspaceBackend.Lore && settings.Lore != null && DirectoryReference.Exists(DirectoryReference.Combine(project.LocalRootPath, ".lore")))
			{
				// Perforce's have table still describes the workspace as Lore took it over: record the files Lore changed since
				if (change <= 0)
				{
					throw new LoreTakeoverException("The workspace isn't synced to a single changelist; finish the sync in Lore mode first.");
				}
				if (LorePerforceSync.IsBranchMovePending(project.DataFolder))
				{
					throw new LoreTakeoverException($"The workspace's files are still from another stream ('ugs switch' moves them to {settings.Lore.Stream} on the next sync); sync it in Lore mode first.");
				}
				// The files are recorded at the changelist on disk, which the state's lags after a sync whose later steps failed
				int instanceChange = await LorePerforceSync.GetInstanceChangeAsync(project, settings.Lore, logger, cancellationToken) ?? throw new LoreTakeoverException("Couldn't find which changelist the workspace's Lore revision mirrors; sync it in Lore mode first.");
				if (instanceChange != change)
				{
					logger.LogInformation("The workspace's files are at CL {Change} (the last sync's CL was {Recorded}); recording them at that.", instanceChange, change);
					change = instanceChange;
				}

				// Prototype (LoreSyncedRecords): records still pending could be for files the repair below doesn't see (content back to the
				// takeover's while Perforce has a newer record), so they're made first, or the switch waits
				if (LoreSyncedRecords.IsActive(project.DataFolder))
				{
					// Open files whose record is still to make get their base from it here (as after a sync), which also drops the record; files
					// it can't handle keep theirs, which the check below waits for
					LorePrepareSubmitResult prepared = await LorePerforceSync.PrepareOpenFilesAsync(perforce, project, settings.Lore, change, null, logger, cancellationToken);
					foreach (string attention in prepared.NeedAttention)
					{
						logger.LogWarning("  open file: {Message}", attention);
					}
					LoreRecordSyncedResult recorded = await LorePerforceSync.RecordSyncedFilesAsync(perforce, project, settings.Lore, 0, logger, cancellationToken);
					if (recorded.Edited is { Count: > 0 })
					{
						throw new LoreTakeoverException($"{LorePerforceSync.GetEditedWithoutCheckoutMessage(recorded.Edited)} The workspace stays in Lore mode; switch again once they are.");
					}
					int stillPending = recorded.Pending;
					if (stillPending > 0)
					{
						throw new LoreTakeoverException($"{stillPending} files Lore wrote aren't recorded in Perforce's have table yet (see the log: open files whose base couldn't be set, or an interrupted sync's, which the next sync records). The workspace stays in Lore mode; switch again once they are.");
					}
				}

				logger.LogInformation("Recording the files Lore changed in Perforce...");
				progress?.Set("Recording the files Lore changed in Perforce...", 0.0f);
				LorePerforceSyncResult result = await LorePerforceSync.RepairHaveTableAsync(perforce, project, settings.Lore, change, logger, cancellationToken, progress);
				if (!result.Succeeded)
				{
					throw new LoreTakeoverException($"{result.Message} The workspace stays in Lore mode; switching it to Perforce mode again retries.");
				}
				logger.LogInformation("{Message}", result.Message);

				// Perforce now describes the files as they are, so a later switch back to Lore can reuse the instance
				LoreInstanceState instance = await new LoreCli(FindExecutable(), project.LocalRootPath, logger).GetStateAsync(cancellationToken);
				settings.Lore.TakeoverChange = change;
				settings.Lore.TakeoverRevision = instance.Revision;

				// Saved now, so a failure below leaves a Lore workspace whose takeover matches the have table just recorded
				if (!settings.Save(logger))
				{
					throw new LoreTakeoverException("Couldn't save the workspace's settings (see the log), so the workspace stays in Lore mode; switching it to Perforce mode again retries.");
				}
				LoreWorkspaceBackup.Save(project.LocalRootPath, logger);
			}

			// Perforce mode as it was: the client's own line endings, and CRLF for the text files converted to LF for Lore mode
			await LoreLineEndings.RestoreAsync(perforce, project, progress, logger, cancellationToken);

			settings.Backend = WorkspaceBackend.Perforce;
			if (!settings.Save(logger))
			{
				// The kept files and records below still belong to the Lore workspace the settings file says it is
				settings.Backend = WorkspaceBackend.Lore;
				throw new LoreTakeoverException("Couldn't save the workspace's settings (see the log), so the workspace stays in Lore mode; switching it to Perforce mode again retries.");
			}
			LoreWorkspaceBackup.Save(project.LocalRootPath, logger);
			LorePerforceSync.ForgetKeptFiles(project);
			LoreSyncedRecords.Deactivate(project.DataFolder);
			// Perforce mode's have table is Perforce's own from now on: put-backs still waiting would be stale by the next switch to Lore mode
			new LoreHavePending().Save(project.DataFolder);

			string message = "The workspace syncs through Perforce again. Its Lore instance is kept, so switching back to Lore mode needs no takeover.";
			logger.LogInformation("{Message}", message);
			return new LoreSwitchResult(message);
		}

		/// <summary>
		/// Switches a workspace to Lore mode. If it has no Lore instance, or Perforce synced it since Lore last did, Lore first takes over the
		/// files already on disk: files open in Perforce are shelved in a backup changelist, then stay open with their changes.
		/// </summary>
		/// <param name="perforce">Connection for the workspace</param>
		/// <param name="project">Project in the workspace</param>
		/// <param name="settings">The workspace's settings (saved)</param>
		/// <param name="change">Changelist the workspace is synced to</param>
		/// <param name="relativeSyncPaths">Sync paths of the workspace's syncs, from WorkspaceUpdate.GetRelativeSyncPaths</param>
		/// <param name="syncFilter">Combined sync filter of the workspace's syncs</param>
		/// <param name="updateOptions">Options of the workspace's syncs (for the view)</param>
		/// <param name="options">Lore settings to use, and whether local edits may be replaced</param>
		/// <param name="progress">Progress to update, if any</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public static Task<LoreSwitchResult> SwitchToLoreAsync(IPerforceConnection perforce, ProjectInfo project, UserWorkspaceSettings settings, int change, IReadOnlyList<string> relativeSyncPaths, IReadOnlyList<string> syncFilter, WorkspaceUpdateOptions updateOptions, LoreSwitchOptions options, ProgressValue? progress, ILogger logger, CancellationToken cancellationToken)
		{
			return WithTelemetryAsync("Lore_SwitchToLore", perforce, project, settings, () => SwitchToLoreCoreAsync(perforce, project, settings, change, relativeSyncPaths, syncFilter, updateOptions, options, progress, logger, cancellationToken));
		}

		static async Task<LoreSwitchResult> SwitchToLoreCoreAsync(IPerforceConnection perforce, ProjectInfo project, UserWorkspaceSettings settings, int change, IReadOnlyList<string> relativeSyncPaths, IReadOnlyList<string> syncFilter, WorkspaceUpdateOptions updateOptions, LoreSwitchOptions options, ProgressValue? progress, ILogger logger, CancellationToken cancellationToken)
		{
			await RecoverInterruptedTakeoverAsync(perforce, project, logger, cancellationToken);

			logger.LogInformation("Checking the workspace's Lore instance...");
			progress?.Set("Checking the workspace's Lore instance...", 0.0f);
			LoreSwitchPlan plan = await PlanSwitchToLoreAsync(perforce, project, settings, change, relativeSyncPaths, syncFilter, updateOptions, options, logger, cancellationToken);
			change = plan.Change;
			LoreWorkspaceSettings loreSettings = plan.Settings;
			bool alreadyLore = plan.AlreadyLore;
			bool takeOver = plan.TakeOver;
			if (takeOver)
			{
				logger.LogInformation("Lore takes over the files on disk ({Reason}).", plan.TakeOverReason);
				DirectoryReference instanceDir = DirectoryReference.Combine(project.LocalRootPath, ".lore");
				if (DirectoryReference.Exists(instanceDir))
				{
					FileUtils.ForceDeleteDirectory(instanceDir);
				}
			}

			int backupChange = 0;
			LoreTakeoverResult? takeoverResult = null;
			if (takeOver)
			{
				LoreTakeoverResult result = takeoverResult = await LoreTakeover.TakeOverAsync(project, perforce, change, relativeSyncPaths, syncFilter, updateOptions, loreSettings, options.ReplaceLocalEdits, logger, cancellationToken, progress, syncNewerFiles: !alreadyLore);
				loreSettings.AllWrite = result.AllWrite;
				backupChange = result.BackupChange;
				if (alreadyLore)
				{
					// Perforce's records still describe the workspace as Lore first took it over, and the files whose have revision is stale since
					// are still listed in .ugs: both stay as they are
					logger.LogInformation("Lore took the files over again at CL {Change}; Perforce's records still describe CL {Takeover}, as before.", result.Change, loreSettings.TakeoverChange);
				}
				else
				{
					loreSettings.TakeoverChange = result.Change;
					loreSettings.TakeoverRevision = result.Revision.Signature;
					LoreDriftedFiles.Clear(project.DataFolder);
					LoreSyncedRecords.Deactivate(project.DataFolder);
					LorePerforceSync.ClearOpenedAtLastSync(project.DataFolder);
				}

				// Lore compared every file as it took over, so the workspace was just checked (how long a check takes is estimated)
				new LoreCheckState { LastCheckUtc = DateTime.UtcNow, LastSeconds = LoreCheck.EstimateSeconds(result.Files), Files = result.Files }.Save(project.DataFolder);
				if (result.AfterInterruptedTakeover)
				{
					// An earlier, interrupted takeover left files writable: unchanged tracked files that aren't open go back to read-only
					logger.LogInformation("Repairing the read-only attributes the interrupted takeover left...");
					progress?.Set("Repairing read-only attributes...", 0.0f);
					LoreSession session = await LoreSync.OpenSessionAsync(new LoreCli(FindExecutable(), null, logger), project.LocalRootPath, loreSettings, logger, cancellationToken);
					LoreCheckResult check = await LoreCheck.RunAsync(session, project.LocalRootPath, true, ct => LorePerforceSync.TryGetOpenedPathsAsync(perforce, logger, ct), logger, cancellationToken, (paths, ct) => LorePerforceSync.TryGetAlwaysWritablePathsAsync(perforce, project, paths, logger, ct), onPutBack: paths => LoreHavePending.RecordProvisional(project.DataFolder, paths, result.Change), onPutBackFailed: paths => LoreHavePending.RemoveProvisional(project.DataFolder, paths));
					logger.LogInformation("Made {Count} files read-only again in {Time:n1}s.", check.Writable.Count, check.Duration.TotalSeconds);
					FileUtils.ForceDeleteFile(FileReference.Combine(project.DataFolder, "lore-takeover-started.txt"));
				}
			}
			else if (!alreadyLore)
			{
				// The instance matches the changelist Perforce synced the workspace to, so that's what Perforce's have table describes
				LoreInstanceState instance = await new LoreCli(FindExecutable(), project.LocalRootPath, logger).GetStateAsync(cancellationToken);
				loreSettings.AllWrite = await LorePerforceSync.IsAllWriteClientAsync(perforce, cancellationToken);
				loreSettings.TakeoverChange = change;
				loreSettings.TakeoverRevision = instance.Revision;
				LoreSyncedRecords.Deactivate(project.DataFolder);

				// Back to LF line endings, as for a takeover: the client is set to LineEnd share, and the text files Perforce wrote with CRLF are
				// converted to LF in place, keeping their timestamps, so the check below finds them unchanged instead of rewriting them
				bool lineEndingsChanged = await LoreLineEndings.EnsureShareAsync(perforce, project, logger, cancellationToken);
				try
				{
					if (lineEndingsChanged)
					{
						(List<string> dirs, List<string> filePatterns) = LoreSync.SplitSyncPaths(relativeSyncPaths);
						LoreViewMatcher matcher = new LoreViewMatcher(LoreSync.BuildView(relativeSyncPaths, syncFilter, updateOptions));
						string rootPrefix = project.LocalRootPath.FullName.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
						List<string> readOnlyInView = LoreSync.ListByReadOnly(project.LocalRootPath, dirs, logger, filePatterns).ReadOnly.Where(x => x.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase) && matcher.Matches(x.Substring(rootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/'))).ToList();
						HashSet<string>? nonBinaryPaths = await LorePerforceSync.TryGetNonBinaryPathsAsync(perforce, project, logger, cancellationToken);
						LoreLineEndings.ConvertToLf(project, readOnlyInView, progress, logger, cancellationToken, nonBinaryPaths);

						// The files Perforce keeps writable (+w) the takeover converted, as it did
						List<string> alwaysWritable = LoreLineEndings.ReadConvertedAlwaysWritable(project).Select(x => FileReference.Combine(project.LocalRootPath, x).FullName).Where(File.Exists).ToList();
						LoreLineEndings.ConvertAlwaysWritableToLf(project, alwaysWritable, progress, logger, cancellationToken, nonBinaryPaths);
					}
				}
				catch
				{
					await LoreLineEndings.RestoreAsync(perforce, project, null, logger, CancellationToken.None);
					throw;
				}

				// Perforce rewrote files while the workspace was in Perforce mode (syncs, reverts; text files get Perforce's line endings):
				// put the ones that differ from the instance back at its revision, so Lore's record matches the disk. Edits are left alone.
				// A takeover killed after Lore wrote the instance, before it made the files read-only again, left them writable: attributes are
				// checked too then
				FileReference takeoverMarker = FileReference.Combine(project.DataFolder, "lore-takeover-started.txt");
				bool afterInterruptedTakeover = FileReference.Exists(takeoverMarker);
				logger.LogInformation("Checking the workspace's files against the Lore instance{Attributes}...", afterInterruptedTakeover ? " and their read-only attributes (an earlier takeover was interrupted)" : "");
				progress?.Set("Checking the workspace's files against the Lore instance...", 0.0f);
				LoreSession session = await LoreSync.OpenSessionAsync(new LoreCli(FindExecutable(), null, logger), project.LocalRootPath, loreSettings, logger, cancellationToken);
				LoreCheckResult check = await LoreCheck.RunAsync(session, project.LocalRootPath, true, ct => LorePerforceSync.TryGetOpenedPathsAsync(perforce, logger, ct), logger, cancellationToken, afterInterruptedTakeover ? (paths, ct) => LorePerforceSync.TryGetAlwaysWritablePathsAsync(perforce, project, paths, logger, ct) : null, onPutBack: paths => LoreHavePending.RecordProvisional(project.DataFolder, paths, change), onPutBackFailed: paths => LoreHavePending.RemoveProvisional(project.DataFolder, paths));
				if (afterInterruptedTakeover)
				{
					logger.LogInformation("Made {Count} files read-only again.", check.Writable.Count);
					FileUtils.ForceDeleteFile(takeoverMarker);
				}
				LoreCheckState.Record(project.DataFolder, check.Duration);
				await LorePerforceSync.RecordPutBackFilesAsync(perforce, project, check.NotEdited.Concat(check.Extra).ToList(), change, logger, cancellationToken, loreSettings);

				// Edits Perforce has on an older revision than the takeover's (eg. kept through a Lore sync before the switch to Perforce mode,
				// which only the have table remembers): their base, so a later Lore sync that keeps them again doesn't take the takeover's
				Dictionary<string, int> editBases = await LorePerforceSync.GetEditBasesFromHaveTableAsync(perforce, project, check.Edited, _ => new[] { change }, false, logger, cancellationToken);
				if (editBases.Count > 0)
				{
					LoreKeptFiles keptFiles = LoreKeptFiles.Load(project.DataFolder);
					foreach ((string path, int editBase) in editBases)
					{
						keptFiles.BaseChanges[path] = editBase;
					}
					keptFiles.Save(project.DataFolder);
					logger.LogInformation("{Count} files with your changes are based on an older changelist than CL {Change}; kept as such.", editBases.Count, change);
				}

				// Perforce's have table describes the workspace again: no file has a stale have revision, and none was open at a Lore sync
				LoreDriftedFiles.Clear(project.DataFolder);
				LorePerforceSync.ClearOpenedAtLastSync(project.DataFolder);
				logger.LogInformation("Checked in {Time:n1}s: {Repaired} files put back at the instance's revision, {Edited} files with your changes left alone.", check.Duration.TotalSeconds, check.NotEdited.Count + check.Extra.Count, check.Edited.Count);
			}
			else
			{
				logger.LogInformation("The workspace is in Lore mode already.");
			}

			WorkspaceBackend previousBackend = settings.Backend;
			LoreWorkspaceSettings? previousLore = settings.Lore;
			settings.Backend = WorkspaceBackend.Lore;
			settings.Lore = loreSettings;
			if (!settings.Save(logger))
			{
				settings.Backend = previousBackend;
				settings.Lore = previousLore;
				throw new LoreTakeoverException("Couldn't save the workspace's settings (see the log), so the workspace stays in Perforce mode; switching it to Lore mode again retries.");
			}
			LoreWorkspaceBackup.Save(project.LocalRootPath, logger);

			string message = $"The workspace now syncs from the Lore mirror ({loreSettings.Remote}, branch {loreSettings.Branch}, stream {loreSettings.Stream}); Perforce's have table is at CL {loreSettings.TakeoverChange}.";
			logger.LogInformation("{Message}", message);
			if (backupChange > 0)
			{
				logger.LogInformation("The files that were open in Perforce are still open, with their changes; a copy of them is shelved in changelist {Change}.", backupChange);
			}
			return new LoreSwitchResult(message, takeOver, backupChange, change, plan.ChangeFromPerforce, takeoverResult?.Files ?? 0, takeoverResult?.ConvertSeconds ?? 0.0, takeoverResult?.AdoptSeconds ?? 0.0);
		}

		/// <summary>
		/// Works out what switching a workspace to Lore mode does, without changing anything: the Lore settings it gets (the branch mirroring
		/// the stream the Perforce client is on), and whether Lore has to take over the files on disk. Throws <see cref="LoreTakeoverException"/>
		/// if the workspace can't be switched.
		/// </summary>
		public static async Task<LoreSwitchPlan> PlanSwitchToLoreAsync(IPerforceConnection perforce, ProjectInfo project, UserWorkspaceSettings settings, int change, IReadOnlyList<string> relativeSyncPaths, IReadOnlyList<string> syncFilter, WorkspaceUpdateOptions updateOptions, LoreSwitchOptions options, ILogger logger, CancellationToken cancellationToken)
		{
			// The files on disk came from the stream the Perforce client is on (unless the workspace is in Lore mode already, after a Lore
			// stream switch)
			string? clientStream = await perforce.GetCurrentStreamAsync(cancellationToken) ?? project.StreamName;
			if (clientStream == null)
			{
				throw new LoreTakeoverException("Lore mode needs a stream workspace; this Perforce client has no stream.");
			}
			LoreWorkspaceSettings current = settings.Lore ?? new LoreWorkspaceSettings();
			bool alreadyLore = settings.Backend == WorkspaceBackend.Lore && current.TakeoverRevision != null;
			string stream = alreadyLore ? (current.Stream ?? clientStream) : clientStream;
			string remote = options.Remote ?? current.Remote;
			if (String.IsNullOrEmpty(remote))
			{
				throw new LoreTakeoverException($"No Lore mirror is configured for {stream}. Set [Lore] Remote=<mirror> in the project's UGS configuration, eg. Build/UnrealGameSync.ini.");
			}
			LoreWorkspaceSettings loreSettings = new LoreWorkspaceSettings
			{
				Remote = remote,
				Branch = alreadyLore ? (options.Branch ?? current.Branch) : GetTakeoverBranch(stream, options.Branch),
				SharedStore = options.Store ?? current.SharedStore,
				Stream = stream,
				AllWrite = current.AllWrite,
				TakeoverChange = current.TakeoverChange,
				TakeoverRevision = current.TakeoverRevision,
				ClientStream = alreadyLore ? (current.ClientStream ?? clientStream) : clientStream,
				FullCheckIntervalHours = current.FullCheckIntervalHours,
			};
			if (settings.Lore != null && !String.Equals(loreSettings.Branch, current.Branch, StringComparison.OrdinalIgnoreCase))
			{
				logger.LogInformation("The workspace is on {Stream}, so Lore syncs it from branch {Branch} (its Lore settings had branch {Previous}).", stream, loreSettings.Branch, current.Branch);
			}

			// A workspace UGS hasn't synced (or whose last sync didn't finish) is at the changelist Perforce has its files at, if that's one
			// changelist for all of them
			bool changeFromPerforce = false;
			if (change <= 0)
			{
				if (alreadyLore)
				{
					throw new LoreTakeoverException("The workspace's last sync didn't finish, so UGS doesn't know which changelist it's at; sync it first.");
				}
				logger.LogInformation("UGS hasn't synced this workspace; asking Perforce which changelist its files are at...");
				PerforceHaveChange have = await FindPerforceChangeAsync(perforce, project, relativeSyncPaths, syncFilter, updateOptions, cancellationToken);
				if (have.Change <= 0)
				{
					throw new LoreTakeoverException("Perforce has no files of this workspace under its sync paths; sync it first.");
				}
				if (have.NotAtChange > 0)
				{
					string files = (have.NotAtChange == 1) ? "1 file under its sync paths isn't" : $"{have.NotAtChange:N0} files under its sync paths aren't";
					throw new LoreTakeoverException($"UGS hasn't synced this workspace, and Perforce doesn't have its files at one changelist: {files} at CL {have.Change}, where the rest are ({String.Join(", ", have.Examples)}{((have.NotAtChange > have.Examples.Count) ? ", ..." : "")}). Sync the workspace to CL {have.Change} first (Sync To... > Specific Changelist... in UGS, or 'ugs sync {have.Change}'): Perforce then updates just the files that differ. Then switch it to Lore mode.");
				}
				logger.LogInformation("Perforce has the workspace's files at CL {Change}{Until}.", have.Change, (have.Until > have.Change) ? $" (they're the same up to CL {have.Until})" : "");
				change = have.Change;
				changeFromPerforce = true;
			}

			LoreSwitchPlan plan = new LoreSwitchPlan(loreSettings, change, alreadyLore) { ChangeFromPerforce = changeFromPerforce };
			if (!DirectoryReference.Exists(DirectoryReference.Combine(project.LocalRootPath, ".lore")))
			{
				plan.TakeOverReason = "the workspace has no Lore instance yet";
			}
			else if (alreadyLore)
			{
				// In Lore mode already: filter changes and syncs are the sync's business, so only a broken instance is taken over again
				if (!await CanReadInstanceAsync(project, logger, cancellationToken))
				{
					plan.TakeOverReason = "its Lore instance can't be read";
				}
			}
			else
			{
				string? reason = await GetStaleReasonAsync(project, change, relativeSyncPaths, syncFilter, updateOptions, loreSettings, logger, cancellationToken);
				if (reason != null)
				{
					plan.TakeOverReason = $"its Lore instance doesn't match them: {reason}";
				}
			}
			return plan;
		}

		/// <summary>
		/// The changelist Perforce has a workspace's files at, for a workspace UGS hasn't synced
		/// </summary>
		/// <param name="Change">The newest changelist that changed the files under the workspace's sync paths that Perforce has them at, or 0
		/// if Perforce has none of them</param>
		/// <param name="Until">The next changelist that changes them, if known (else 0): the files are the same at every changelist from
		/// <paramref name="Change"/> up to it</param>
		/// <param name="NotAtChange">Number of files under the sync paths (that the sync filter includes, and that aren't open) a sync to
		/// <paramref name="Change"/> would change: 0 if the workspace is at it</param>
		/// <param name="Examples">A few of those files</param>
		internal record class PerforceHaveChange(int Change, int Until, int NotAtChange, IReadOnlyList<string> Examples);

		/// <summary>
		/// Record of 'p4 cstat': whether a client has a changelist's files
		/// </summary>
		internal sealed class CStatRecord
		{
			/// <summary>
			/// The changelist
			/// </summary>
			[PerforceTag("change")]
			public int Change { get; set; }

			/// <summary>
			/// "have", "partial" (some of its files) or "need"
			/// </summary>
			[PerforceTag("status")]
			public string Status { get; set; } = String.Empty;
		}

		/// <summary>
		/// Works out which changelist a workspace UGS hasn't synced is at, from Perforce's have table. The newest changelist of the files it has
		/// under the sync paths is where it starts (deleted files leave no record); the changelists after it that Perforce says the workspace
		/// has, up to the first it needs, move it on. A preview sync to the result shows whether every file the sync filter includes is at it.
		/// Files open in Perforce don't count; their changes are their own.
		/// </summary>
		internal static async Task<PerforceHaveChange> FindPerforceChangeAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativeSyncPaths, IReadOnlyList<string> syncFilter, WorkspaceUpdateOptions updateOptions, CancellationToken cancellationToken)
		{
			List<string> syncPaths = relativeSyncPaths.Select(x => project.ClientRootPath + x).ToList();
			PerforceResponseList<ChangesRecord> changes = await perforce.TryGetChangesAsync(ChangesOptions.None, 1, ChangeStatus.Submitted, syncPaths.Select(x => x + "#have").ToList(), cancellationToken);
			int change = changes.Where(x => x.Succeeded).Select(x => x.Data.Number).DefaultIfEmpty(0).Max();
			if (change <= 0)
			{
				return new PerforceHaveChange(0, 0, 0, Array.Empty<string>());
			}

			// The changelists since, and whether Perforce has them in the workspace ('partial' when it has some of their files, eg. as the sync
			// filter left the others out)
			SortedDictionary<int, bool> needed = new SortedDictionary<int, bool>();
			bool statusKnown = true;
			foreach (PerforceResponse<CStatRecord> response in await perforce.CommandAsync<CStatRecord>("cstat", new List<string>(), syncPaths.Select(x => $"{x}@{change},@now").ToList(), null, cancellationToken))
			{
				if (response.Succeeded && response.Data.Change > 0)
				{
					bool need = response.Data.Status.Equals("need", StringComparison.OrdinalIgnoreCase);
					needed[response.Data.Change] = need || (needed.TryGetValue(response.Data.Change, out bool other) && other);
				}
				else if (!response.Succeeded && response.Error!.Generic != PerforceGenericCode.Empty)
				{
					statusKnown = false;
				}
			}
			int until = 0;
			foreach ((int number, bool need) in needed)
			{
				if (need)
				{
					until = number;
					break;
				}
				change = Math.Max(change, number);
			}
			if (!statusKnown)
			{
				until = 0;
			}

			HashSet<string> opened = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (OpenedRecord record in await perforce.OpenedAsync(OpenedOptions.None, FileSpecList.Any, cancellationToken).ToListAsync(cancellationToken))
			{
				opened.Add(record.DepotFile);
			}

			FileFilter filter = WorkspaceUpdate.CreateTransferFilter(WorkspaceUpdate.CreateSyncFileFilter(syncFilter), updateOptions);
			int notAtChange = 0;
			List<string> examples = new List<string>();
			await foreach (PerforceResponse<SyncRecord> response in perforce.TrySyncAsync(SyncOptions.PreviewOnly, syncPaths.Select(x => $"{x}@{change}").ToList(), cancellationToken))
			{
				if (!response.Succeeded)
				{
					throw new LoreTakeoverException($"Perforce couldn't say whether the workspace's files are at CL {change}: {response.Error}");
				}
				if (response.Info != null)
				{
					continue;
				}
				SyncRecord record = response.Data;
				string depotFile = record.DepotFile.ToString();
				if (opened.Contains(depotFile))
				{
					continue;
				}
				string relativePath;
				try
				{
					relativePath = PerforceUtils.GetClientRelativePath(project.LocalRootPath, new FileReference(record.Path.ToString()));
				}
				catch (PathTooLongException)
				{
					relativePath = "";
				}
				if (relativePath.Length == 0 || filter.Matches(relativePath))
				{
					if (examples.Count < 3)
					{
						string how = record.Action switch
						{
							SyncAction.Added => "missing",
							SyncAction.Deleted => "deleted by then",
							_ => $"#{record.Revision} at that changelist",
						};
						examples.Add($"{depotFile} ({how})");
					}
					notAtChange++;
				}
			}
			return new PerforceHaveChange(change, until, notAtChange, examples);
		}

		/// <summary>
		/// Perforce file specs, relative to the client root, for the files under a workspace's directory sync paths that the exclusions of its
		/// sync filter leave out (patterns as <see cref="FileFilter.AddRule(string, FileFilterType)"/> reads them). The last rule that matches
		/// a file wins, so where a later line may include files again (eg. a filter that excludes everything, then includes folders), the
		/// exclusion isn't counted; neither are exclusions a file spec can't express. Counts made with these are about right, not exact.
		/// </summary>
		public static List<string> GetFilteredOutSpecs(IReadOnlyList<string> relativeSyncPaths, IReadOnlyList<string> syncFilter)
		{
			List<string> dirs = relativeSyncPaths.Where(x => x.StartsWith('/') && x.EndsWith("/...", StringComparison.Ordinal)).Select(x => x.Substring(1, x.Length - 4)).ToList();
			List<string> lines = syncFilter.Select(x => x.Trim()).Where(x => x.Length > 0 && !x.StartsWith(';') && !x.StartsWith('#')).ToList();
			List<string> specs = new List<string>();
			for (int idx = 0; idx < lines.Count; idx++)
			{
				string? pattern = lines[idx].StartsWith('-') ? NormalizeFilterPattern(lines[idx].Substring(1)) : null;
				if (pattern != null)
				{
					// Includes after it, normalized (null where a file spec can't express one: it may include anything)
					List<string?> laterIncludes = lines.Skip(idx + 1).Where(x => !x.StartsWith('-')).Select(x => NormalizeFilterPattern(x.TrimStart('+'))).ToList();
					foreach (string dir in dirs)
					{
						List<string> dirSpecs = new List<string>();
						AddSpecsUnderDirectory(pattern, dir, "", dirSpecs);
						specs.AddRange(dirSpecs.Where(spec => !laterIncludes.Any(include => include == null || MayOverlap(spec, include))));
					}
				}
			}
			return specs.Distinct(StringComparer.OrdinalIgnoreCase).ToList();
		}

		// Whether two root-relative patterns may match a common file: their leading components agree as far as both go without a "..."
		static bool MayOverlap(string first, string second)
		{
			string[] firstParts = first.Split('/');
			string[] secondParts = second.Split('/');
			for (int idx = 0; idx < firstParts.Length && idx < secondParts.Length; idx++)
			{
				string firstPart = firstParts[idx];
				string secondPart = secondParts[idx];
				if (firstPart.Contains("...", StringComparison.Ordinal) || secondPart.Contains("...", StringComparison.Ordinal))
				{
					return true;
				}
				bool firstWild = firstPart.Contains('*', StringComparison.Ordinal);
				bool secondWild = secondPart.Contains('*', StringComparison.Ordinal);
				if (firstWild && secondWild)
				{
					return true;
				}
				if (!(firstWild ? MatchesComponent(firstPart, secondPart) : secondWild ? MatchesComponent(secondPart, firstPart) : firstPart.Equals(secondPart, StringComparison.OrdinalIgnoreCase)))
				{
					return false;
				}
			}
			return true;
		}

		// A sync filter pattern relative to the root, normalized as FileFilter.AddRule does it (an unanchored pattern applies at any depth, and
		// every "..." is a path component of its own), or null if a Perforce file spec can't express it
		static string? NormalizeFilterPattern(string pattern)
		{
			string normalized = pattern.Trim().Replace('\\', '/');
			if (normalized.StartsWith('/'))
			{
				normalized = normalized.Substring(1);
			}
			else if (!normalized.StartsWith("...", StringComparison.Ordinal))
			{
				normalized = ".../" + normalized;
			}
			if (normalized.EndsWith('/'))
			{
				normalized += "...";
			}
			for (int idx = normalized.IndexOf("...", StringComparison.Ordinal); idx != -1; idx = normalized.IndexOf("...", idx, StringComparison.Ordinal))
			{
				if (idx > 0 && normalized[idx - 1] != '/')
				{
					normalized = normalized.Insert(idx, "*/");
					idx += 2;
				}
				idx += 3;
				if (idx < normalized.Length && normalized[idx] != '/')
				{
					normalized = normalized.Insert(idx, "/*");
					idx += 2;
				}
			}

			// '?' and trailing-dot (no extension) rules have no file spec equivalent; '@', '#' and '%' mean something else in one
			if (normalized.Length == 0 || normalized.IndexOfAny(new[] { '?', '@', '#', '%', '{', '}' }) >= 0 || normalized.Split('/').Any(x => x.EndsWith('.') && x != "..."))
			{
				return null;
			}
			return normalized;
		}

		// Adds the specs for the files under a directory (empty, or ending with a slash) that a root-relative pattern matches; 'under' is the
		// part of the directory matched so far
		static void AddSpecsUnderDirectory(string pattern, string dir, string under, List<string> specs)
		{
			if (pattern.StartsWith(".../", StringComparison.Ordinal))
			{
				// "..." takes the rest of the directory and maybe more below it, or only some of its components, the rest of the pattern
				// matching from there
				AddDirectoryWildcardVariants(under + dir + pattern, 0, specs);
				string rest = pattern.Substring(4);
				for (int idx = 0; idx < dir.Length; idx = dir.IndexOf('/', idx) + 1)
				{
					AddSpecsUnderDirectory(rest, dir.Substring(idx), under + dir.Substring(0, idx), specs);
				}
			}
			else if (dir.Length == 0 || pattern == "...")
			{
				AddDirectoryWildcardVariants(under + dir + pattern, 0, specs);
			}
			else
			{
				int patternSlash = pattern.IndexOf('/', StringComparison.Ordinal);
				int dirSlash = dir.IndexOf('/', StringComparison.Ordinal);
				if (patternSlash >= 0 && MatchesComponent(pattern.Substring(0, patternSlash), dir.Substring(0, dirSlash)))
				{
					AddSpecsUnderDirectory(pattern.Substring(patternSlash + 1), dir.Substring(dirSlash + 1), under + dir.Substring(0, dirSlash + 1), specs);
				}
			}
		}

		// Perforce's "..." between two slashes matches one directory or more, the filter's also none: adds the spec with each such "..." as it
		// is, and without it
		static void AddDirectoryWildcardVariants(string spec, int start, List<string> specs)
		{
			int idx = spec.IndexOf(".../", start, StringComparison.Ordinal);
			if (idx < 0 || specs.Count > 1000)
			{
				specs.Add(spec);
			}
			else
			{
				AddDirectoryWildcardVariants(spec.Remove(idx, 4), idx, specs);
				AddDirectoryWildcardVariants(spec, idx + 4, specs);
			}
		}

		// Whether a pattern's path component matches a directory name (with '*' wildcards)
		static bool MatchesComponent(string pattern, string name)
		{
			string regex = "^" + Regex.Escape(pattern).Replace("\\*", "[^/]*", StringComparison.Ordinal) + "$";
			return Regex.IsMatch(name, regex, RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
		}

		/// <summary>
		/// Files Perforce has in a workspace under its sync paths that the sync filter leaves out, by exclusion (an upper bound: see
		/// <see cref="GetFilteredOutSpecs"/>): Lore's view doesn't have them, so Lore mode leaves them as they are
		/// </summary>
		/// <returns>Client-relative file spec and number of files, most files first</returns>
		public static async Task<List<(string Spec, int Files)>> FindFilteredOutFilesAsync(IPerforceConnection perforce, ProjectInfo project, IReadOnlyList<string> relativeSyncPaths, IReadOnlyList<string> syncFilter, CancellationToken cancellationToken)
		{
			List<(string Spec, int Files)> found = new List<(string, int)>();
			foreach (IReadOnlyList<string> batch in GetFilteredOutSpecs(relativeSyncPaths, syncFilter).Batch(50))
			{
				// 'sizes -s' has one record per argument, in order (with a count of 0 when nothing matches)
				PerforceResponseList<SizesRecord> sizes = await perforce.TrySizesAsync(SizesOptions.CalculateSum, batch.Select(x => $"{project.ClientRootPath}/{x}#have").ToList(), cancellationToken);
				for (int idx = 0; idx < batch.Count && idx < sizes.Count; idx++)
				{
					if (sizes[idx].Succeeded && sizes[idx].Data.Count > 0)
					{
						found.Add(("/" + batch[idx], sizes[idx].Data.Count));
					}
				}
			}
			return found.OrderByDescending(x => x.Files).ToList();
		}

		static async Task<bool> CanReadInstanceAsync(ProjectInfo project, ILogger logger, CancellationToken cancellationToken)
		{
			try
			{
				await new LoreCli(FindExecutable(), project.LocalRootPath, logger).GetStateAsync(cancellationToken);
				return true;
			}
			catch (LoreException)
			{
				return false;
			}
		}

		static FileReference FindExecutable() => LoreCli.FindExecutable() ?? throw new LoreTakeoverException($"lore.exe was not found on the PATH; set {LoreCli.ExecutableEnvVarName} to its location.");

		/// <summary>
		/// Returns why an existing Lore instance can't be used as it is (Perforce synced the workspace to another changelist, or the sync
		/// filter changed), or null if it matches. An instance at another revision matches if no file in the view differs between it and the
		/// workspace's changelist: a Lore sync that changes no file in the view leaves the instance where it is, and the changelist of a
		/// workspace UGS never synced is the newest that changed its files.
		/// </summary>
		/// <param name="project">Project in the workspace</param>
		/// <param name="change">Changelist the workspace is at</param>
		/// <param name="relativeSyncPaths">Sync paths of the workspace's syncs</param>
		/// <param name="syncFilter">Combined sync filter of the workspace's syncs</param>
		/// <param name="updateOptions">Options of the workspace's syncs (for the view)</param>
		/// <param name="settings">Lore settings the workspace gets</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		static async Task<string?> GetStaleReasonAsync(ProjectInfo project, int change, IReadOnlyList<string> relativeSyncPaths, IReadOnlyList<string> syncFilter, WorkspaceUpdateOptions updateOptions, LoreWorkspaceSettings settings, ILogger logger, CancellationToken cancellationToken)
		{
			LoreCli cli = new LoreCli(FindExecutable(), null, logger);

			List<string> view = LoreSync.BuildView(relativeSyncPaths, syncFilter, updateOptions);
			if (!LoreSync.ViewMatches(project.LocalRootPath, view))
			{
				return "the sync filter changed";
			}

			LoreInstanceState instance;
			try
			{
				instance = await cli.ForInstance(project.LocalRootPath).GetStateAsync(cancellationToken);
			}
			catch (LoreException ex)
			{
				// Eg. left half made by an interrupted takeover
				return $"the instance can't be read ({ex.Message})";
			}
			LoreRevisionIndex index;
			try
			{
				index = await LoreSync.OpenIndexAsync(cli, LoreSync.GetSharedStoreDir(project.LocalRootPath, settings), settings, logger, cancellationToken, change);
			}
			catch (LoreException ex)
			{
				throw new LoreTakeoverException(LoreAccess.DescribeFailure(ex, settings.Remote) ?? $"Unable to read branch {settings.Branch} of the Lore mirror: {ex.Message}") { LoginRequired = LoreAccess.IsLoginFailure(ex) };
			}
			LoreIndexEntry? entry = await LoreSync.ResolveChangeAsync(index, change, cancellationToken);
			if (entry == null)
			{
				return $"the workspace is at CL {change}, which the mirror has no revision for";
			}
			if (entry.Value.Signature != instance.Revision)
			{
				int differences;
				try
				{
					differences = (await cli.ForInstance(project.LocalRootPath).DiffRevisionsAsync(instance.Revision, entry.Value.Signature, cancellationToken)).Count(x => x.IsFile);
				}
				catch (LoreException ex)
				{
					return $"the workspace is at CL {change} and the instance at revision {instance.RevisionNumber} ({ex.Message})";
				}
				if (differences > 0)
				{
					return $"the workspace is at CL {change} and the instance at revision {instance.RevisionNumber}, where {differences:N0} files differ";
				}
				logger.LogInformation("The Lore instance is at revision {Revision}, whose files in the view are the same as at CL {Change} (revision {ChangeRevision}).", instance.RevisionNumber, change, entry.Value.Number);
			}
			return null;
		}
	}
}
