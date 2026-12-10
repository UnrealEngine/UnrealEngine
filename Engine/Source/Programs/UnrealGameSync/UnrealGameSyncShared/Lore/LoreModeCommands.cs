// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// A Lore mode command can't do what was asked, for a reason the user has to sort out (the message says what)
	/// </summary>
	public class LoreCommandException : Exception
	{
		/// <summary>
		/// Constructor
		/// </summary>
		public LoreCommandException(string message) : base(message)
		{
		}

		/// <summary>
		/// Whether Lore has no valid login for the mirror (logging in, eg. with 'ugs lore-login', may fix it)
		/// </summary>
		public bool LoginRequired { get; init; }
	}

	/// <summary>
	/// The workspace a Lore mode command works on, as a front end has it (the command line tool's command context, the GUI's workspace)
	/// </summary>
	public sealed class LoreCommandContext
	{
		/// <summary>
		/// Connection for the workspace
		/// </summary>
		public IPerforceConnection Perforce { get; }

		/// <summary>
		/// Project in the workspace
		/// </summary>
		public ProjectInfo Project { get; }

		/// <summary>
		/// The workspace's settings (commands that switch the backend change and save them)
		/// </summary>
		public UserWorkspaceSettings WorkspaceSettings { get; }

		/// <summary>
		/// The user's settings for the project
		/// </summary>
		public UserProjectSettings ProjectSettings { get; }

		/// <summary>
		/// The user's global settings
		/// </summary>
		public GlobalSettingsFile GlobalSettings { get; }

		/// <summary>
		/// The project's configuration
		/// </summary>
		public ConfigFile ProjectConfig { get; }

		/// <summary>
		/// Changelist the workspace is synced to (from its state; -1 if the last sync didn't finish)
		/// </summary>
		public int CurrentChange { get; }

		/// <summary>
		/// Logger for the command's output
		/// </summary>
		public ILogger Logger { get; }

		/// <summary>
		/// Progress to update, if the front end shows it
		/// </summary>
		public ProgressValue? Progress { get; init; }

		/// <summary>
		/// The workspace's state, for commands that record the changelist it's at (a switch to Lore mode of a workspace UGS hadn't synced)
		/// </summary>
		public WorkspaceStateWrapper? State { get; init; }

		/// <summary>
		/// Cancellation token
		/// </summary>
		public CancellationToken CancellationToken { get; init; }

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreCommandContext(IPerforceConnection perforce, ProjectInfo project, UserWorkspaceSettings workspaceSettings, UserProjectSettings projectSettings, GlobalSettingsFile globalSettings, ConfigFile projectConfig, int currentChange, ILogger logger)
		{
			Perforce = perforce;
			Project = project;
			WorkspaceSettings = workspaceSettings;
			ProjectSettings = projectSettings;
			GlobalSettings = globalSettings;
			ProjectConfig = projectConfig;
			CurrentChange = currentChange;
			Logger = logger;
		}
	}

	/// <summary>
	/// What switching a workspace to Lore mode does, for the user to confirm (see <see cref="LoreModeCommands.PreviewSwitchToLoreAsync"/>)
	/// </summary>
	/// <param name="Plan">The switch's plan</param>
	/// <param name="Lines">What it does, one point per line</param>
	/// <param name="OpenFiles">Number of files open in Perforce (shelved as a backup by a takeover)</param>
	public record class LoreSwitchPreview(LoreSwitchPlan Plan, IReadOnlyList<string> Lines, int OpenFiles)
	{
		/// <summary>
		/// The same, in a few short points for the GUI's confirmation (the details in <see cref="Lines"/> go to the log)
		/// </summary>
		public IReadOnlyList<string> Summary { get; init; } = Array.Empty<string>();
	}

	/// <summary>
	/// Lore mode's operations, one per command of the command line tool. 'ugs' runs them from its commands, and the GUI calls them directly:
	/// front ends gather the inputs and show the results, and hold none of the logic.
	/// </summary>
	public static class LoreModeCommands
	{
		/// <summary>
		/// 'ugs backend lore -Preview': what switching the workspace to Lore mode does, after checking what would stop it (the Lore login, the
		/// mirror having the workspace's changelist, open files Perforce can't shelve). Nothing is changed.
		/// </summary>
		/// <param name="context">The workspace</param>
		/// <param name="options">Lore settings to use</param>
		/// <param name="binaries">Whether the workspace's syncs get precompiled binaries</param>
		public static async Task<LoreSwitchPreview> PreviewSwitchToLoreAsync(LoreCommandContext context, LoreSwitchOptions options, bool binaries)
		{
			CheckLoreModeEnabled(context);
			ILogger logger = context.Logger;
			CancellationToken cancellationToken = context.CancellationToken;
			WorkspaceSyncInputs inputs = WorkspaceSyncInputs.Create(context.Project, context.WorkspaceSettings, context.ProjectSettings, context.GlobalSettings, context.ProjectConfig, binaries);
			LoreSwitchPlan plan = await LoreBackendSwitch.PlanSwitchToLoreAsync(context.Perforce, context.Project, context.WorkspaceSettings, context.CurrentChange, inputs.RelativeSyncPaths, inputs.SyncFilter, inputs.Options, WithConfiguredRemote(context, options), logger, cancellationToken);
			LoreWorkspaceSettings loreSettings = plan.Settings;
			if (plan.AlreadyLore && !plan.TakeOver)
			{
				return new LoreSwitchPreview(plan, new[] { $"The workspace is in Lore mode already ({loreSettings.Remote}, branch {loreSettings.Branch})." }, 0);
			}

			FileReference executable = LoreCli.FindExecutable() ?? throw new LoreCommandException($"lore.exe was not found on the PATH; set {LoreCli.ExecutableEnvVarName} to its location.");
			LoreCli cli = new LoreCli(executable, null, logger);
			LoreAccessResult access = await LoreAccess.CheckAsync(cli, loreSettings.Remote, cancellationToken);
			if (access.State != LoreAccessState.Ok)
			{
				throw new LoreCommandException(access.Message) { LoginRequired = access.State == LoreAccessState.NotAuthenticated || access.State == LoreAccessState.NotAuthorized };
			}

			List<string> lines = new List<string>();
			int openFiles = 0;
			if (plan.TakeOver)
			{
				LoreRevisionIndex index = await LoreSync.OpenIndexAsync(cli, LoreSync.GetSharedStoreDir(context.Project.LocalRootPath, loreSettings), loreSettings, logger, cancellationToken, plan.Change);
				LoreIndexEntry? target = await LoreSync.ResolveChangeAsync(index, plan.Change, cancellationToken);
				if (target == null)
				{
					throw new LoreCommandException(index.IsNewerThanMirror(plan.Change) ? $"The Lore mirror hasn't reached CL {plan.Change} yet (it's at CL {index.Newest?.Change}); try again once it has." : $"The Lore mirror has no revision for CL {plan.Change}.");
				}

				// Open files are shelved first, as a backup, which Perforce refuses for files with a resolve pending
				List<OpenedRecord> opened = await context.Perforce.OpenedAsync(OpenedOptions.None, FileSpecList.Any, cancellationToken).ToListAsync(cancellationToken);
				int unresolved = 0;
				foreach (IReadOnlyList<string> batch in opened.Select(x => x.DepotFile).Batch(200))
				{
					await foreach (PerforceResponse<FStatRecord> response in context.Perforce.TryFStatAsync(FStatOptions.OnlyUnresolved, batch.ToList(), cancellationToken))
					{
						if (response.Succeeded && response.Data.DepotFile != null)
						{
							unresolved++;
						}
					}
				}
				if (unresolved > 0)
				{
					throw new LoreCommandException($"{unresolved} open files have a resolve pending; resolve them first, so the files open in Perforce can be shelved as a backup before Lore takes over.");
				}
				openFiles = opened.Count;

				lines.Add($"Lore takes over the files already on disk ({plan.TakeOverReason}). It reads every file under the workspace's sync paths once, keeps the files that match CL {plan.Change} (revision {target.Value.Number} of branch {loreSettings.Branch}) and downloads only those that differ. On a large workspace this takes a while.");
				string? lineEndNote = await GetLineEndingsNoteAsync(context.Perforce, cancellationToken);
				if (lineEndNote != null)
				{
					lines.Add(lineEndNote);
				}
				lines.Add((opened.Count > 0)
					? $"{opened.Count} files are open in Perforce: they're shelved in a new changelist as a backup first, and stay open with your changes."
					: "No files are open in Perforce.");
				lines.Add("Writable files that aren't open in Perforce (local edits) stop the takeover, as Lore would replace them.");

				// Lore's view is the sync filter's: what the workspace has that the filter leaves out stays as it is
				Stopwatch filteredOutTimer = Stopwatch.StartNew();
				List<(string Spec, int Files)> filteredOut = await LoreBackendSwitch.FindFilteredOutFilesAsync(context.Perforce, context.Project, inputs.RelativeSyncPaths, inputs.SyncFilter, cancellationToken);
				logger.LogInformation("Found {Files:N0} files the sync filter leaves out in {Time:n1}s.", filteredOut.Sum(x => x.Files), filteredOutTimer.Elapsed.TotalSeconds);
				if (filteredOut.Count > 0)
				{
					string where = String.Join(", ", filteredOut.Take(3).Select(x => $"{x.Spec} ({x.Files:N0})"));
					// A workspace UGS never synced hasn't had the filter applied: its first sync in Perforce mode offers to remove what it leaves out
					string remove = plan.ChangeFromPerforce ? " If you don't, a sync in Perforce mode before switching offers to remove them (UGS hasn't applied the sync filter to this workspace yet)." : "";
					lines.Add($"Your sync filter leaves out about {filteredOut.Sum(x => x.Files):N0} files this workspace has, eg. {where}{((filteredOut.Count > 3) ? $" and {filteredOut.Count - 3} more" : "")}. Lore mode doesn't update or remove them: they stay at the changelist they're at now. If you need them, include them in the sync filter (Options > Sync Filter...) before switching.{remove}");
				}
			}
			else
			{
				lines.Add($"The workspace's Lore instance still matches its files at CL {plan.Change}, so Lore reuses it: the files Perforce rewrote since are checked against it, and edits are left alone.");
				string? lineEndNote = await GetLineEndingsNoteAsync(context.Perforce, cancellationToken);
				if (lineEndNote != null)
				{
					lines.Add(lineEndNote);
				}
			}
			if (plan.ChangeFromPerforce)
			{
				lines.Insert(0, $"UGS hasn't synced this workspace before. Perforce has its files at CL {plan.Change} (the newest changelist that changed them), so that's the changelist it's at in Lore mode.");
			}
			lines.Add($"Syncs then come from the Lore mirror ({loreSettings.Remote}, branch {loreSettings.Branch}) instead of Perforce. Perforce's have table stays at CL {(plan.AlreadyLore ? loreSettings.TakeoverChange : plan.Change)}; preparing a submit records your open files' bases in Perforce.");

			// The same for the GUI's confirmation, in a few short points: what changes for the user, what the switch does, and anything they may
			// want to do first. The details above go to the log.
			List<string> summary = new List<string>();
			summary.Add("Syncs come from the Lore mirror instead of Perforce. Checkouts and submits still go through Perforce, as usual.");
			summary.Add($"Switching to Lore at CL {plan.Change}.");
			if (plan.TakeOver)
			{
				summary.Add("Lore checks every file your sync filter includes and downloads only what differs.");
				if (openFiles > 0)
				{
					summary.Add((openFiles == 1) ? "Your checked-out file is shelved in a backup changelist first, and stays checked out." : $"Your {openFiles:N0} checked-out files are shelved in a backup changelist first, and stay checked out.");
				}
			}
			else
			{
				summary.Add("This workspace was in Lore mode before, so switching back is quick: only the files Perforce changed since are checked.");
			}
			if (await LorePerforceSync.WritesCrlfAsync(context.Perforce, cancellationToken))
			{
				summary.Add(await LorePerforceSync.IsAllWriteClientAsync(context.Perforce, cancellationToken)
					? "Your Perforce workspace is set to LF line endings while in Lore mode. As all its files are writable, Lore rewrites its text files, so the next build recompiles a lot."
					: "Your Perforce workspace is set to LF line endings while in Lore mode; switching back to Perforce mode restores them.");
			}
			return new LoreSwitchPreview(plan, lines, openFiles) { Summary = summary };
		}

		/// <summary>
		/// What switching to Lore mode does to the workspace's line endings, for the switch's confirmation, or null if nothing (the client
		/// writes LF already)
		/// </summary>
		static async Task<string?> GetLineEndingsNoteAsync(IPerforceConnection perforce, CancellationToken cancellationToken)
		{
			if (!await LorePerforceSync.WritesCrlfAsync(perforce, cancellationToken))
			{
				return null;
			}
			string lineEnd = await LoreLineEndings.GetLineEndAsync(perforce, cancellationToken) ?? "local";
			if (await LorePerforceSync.IsAllWriteClientAsync(perforce, cancellationToken))
			{
				return $"Your Perforce workspace's line endings are set from {lineEnd} to share, so Perforce writes text files with LF as Lore and the depot have them (switching back to Perforce mode puts {lineEnd} back). Its files are all writable (allwrite), so UGS can't tell the files Perforce wrote with Windows line endings (CRLF) from your edits: Lore rewrites them with LF, and the new timestamps mean the next build recompiles what uses them.";
			}
			return $"Your Perforce workspace's line endings are set from {lineEnd} to share, so Perforce writes text files with LF as Lore and the depot have them (switching back to Perforce mode puts {lineEnd} back). The text files Perforce wrote with Windows line endings (CRLF) are converted to LF first, keeping their timestamps, so Lore finds them unchanged: nothing is downloaded or rebuilt for them. Writable files (your edits, files open in Perforce) and batch files keep CRLF; batch files Lore writes are converted to CRLF.";
		}

		// The mirror configured for the workspace (user settings, then project configuration), for a workspace without a Lore instance yet
		// (one with an instance keeps its mirror); an explicit -Remote wins
		static LoreSwitchOptions WithConfiguredRemote(LoreCommandContext context, LoreSwitchOptions options)
		{
			string? configured = LoreWorkspace.GetConfiguredRemote(context.Project.StreamName, context.ProjectConfig, context.GlobalSettings.Global.LoreMirrors);
			if (options.Remote != null || configured == null || context.WorkspaceSettings.Lore?.TakeoverRevision != null)
			{
				return options;
			}
			return new LoreSwitchOptions { Remote = configured, Branch = options.Branch, Store = options.Store, ReplaceLocalEdits = options.ReplaceLocalEdits };
		}

		// Switching to Lore mode is behind a feature flag; a workspace already in Lore mode (eg. taken over again) isn't refused
		static void CheckLoreModeEnabled(LoreCommandContext context)
		{
			if (!context.GlobalSettings.Global.EnableLoreMode && !LoreWorkspace.IsLoreMode(context.WorkspaceSettings))
			{
				throw new LoreCommandException("Lore mode isn't enabled. Turn it on in Options > Application Settings > Lore Mode, or set EnableLoreMode in the global settings file (Global.json), then try again.");
			}
		}

		/// <summary>
		/// 'ugs backend lore': switches the workspace to Lore mode (see <see cref="LoreBackendSwitch.SwitchToLoreAsync"/>)
		/// </summary>
		/// <param name="context">The workspace</param>
		/// <param name="options">Lore settings to use, and whether local edits may be replaced</param>
		/// <param name="binaries">Whether the workspace's syncs get precompiled binaries</param>
		public static async Task<LoreSwitchResult> SwitchToLoreAsync(LoreCommandContext context, LoreSwitchOptions options, bool binaries)
		{
			CheckLoreModeEnabled(context);
			WorkspaceSyncInputs inputs = WorkspaceSyncInputs.Create(context.Project, context.WorkspaceSettings, context.ProjectSettings, context.GlobalSettings, context.ProjectConfig, binaries);
			LoreSwitchResult result = await LoreBackendSwitch.SwitchToLoreAsync(context.Perforce, context.Project, context.WorkspaceSettings, context.CurrentChange, inputs.RelativeSyncPaths, inputs.SyncFilter, inputs.Options, WithConfiguredRemote(context, options), context.Progress, context.Logger, context.CancellationToken);
			if (result.ChangeFromPerforce)
			{
				// UGS hadn't synced the workspace: it's at the changelist Lore took it over at now, as after a sync
				context.State?.Modify(x => x.CurrentChangeNumber = result.Change);
			}
			return result;
		}

		/// <summary>
		/// 'ugs backend perforce': switches the workspace back to Perforce mode (see <see cref="LoreBackendSwitch.SwitchToPerforceAsync"/>)
		/// </summary>
		public static Task<LoreSwitchResult> SwitchToPerforceAsync(LoreCommandContext context)
		{
			return LoreBackendSwitch.SwitchToPerforceAsync(context.Perforce, context.Project, context.WorkspaceSettings, context.CurrentChange, context.Progress, context.Logger, context.CancellationToken);
		}

		/// <summary>
		/// 'ugs lore-login [-CheckOnly]': checks access to the mirror, running the browser sign-in if there's no valid login (unless only
		/// checking). Returns the access once done.
		/// </summary>
		public static async Task<LoreAccessResult> LoginAsync(string remote, bool checkOnly, ILogger logger, CancellationToken cancellationToken)
		{
			FileReference executable = LoreCli.FindExecutable() ?? throw new LoreCommandException($"lore.exe was not found on the PATH; set {LoreCli.ExecutableEnvVarName} to its location.");
			LoreCli cli = new LoreCli(executable, null, logger);

			LoreAccessResult access = await LoreAccess.CheckAsync(cli, remote, cancellationToken);
			if ((access.State == LoreAccessState.NotAuthenticated || access.State == LoreAccessState.NotAuthorized) && !checkOnly)
			{
				logger.LogInformation("{Message}", access.Message);
				logger.LogInformation("Starting Lore login for {Host} (a browser window opens to sign in)...", LoreAccess.GetHost(remote));
				if (await LoreAccess.LoginAsync(cli, remote, logger, cancellationToken))
				{
					access = await LoreAccess.CheckAsync(cli, remote, cancellationToken);
				}
			}
			return access;
		}

		/// <summary>
		/// 'ugs lore-check [-Repair]': compares every file with the workspace's Lore revision, finding the files Perforce changed outside UGS
		/// (P4V's Get Latest, Get Revision, reverting a file), and with <paramref name="repair"/> puts them back at the workspace's revision.
		/// Files open in Perforce and other writable files are the user's and are left alone.
		/// </summary>
		public static async Task<LoreCheckResult> CheckAsync(LoreCommandContext context, bool repair)
		{
			UserWorkspaceSettings settings = context.WorkspaceSettings;
			if (!LoreWorkspace.IsLoreMode(settings) || settings.Lore == null)
			{
				throw new LoreCommandException("The workspace syncs through Perforce; this checks workspaces in Lore mode.");
			}
			ILogger logger = context.Logger;
			FileReference executable = LoreCli.FindExecutable() ?? throw new LoreCommandException($"lore.exe was not found on the PATH; set {LoreCli.ExecutableEnvVarName} to its location.");
			LoreCli cli = new LoreCli(executable, null, logger);
			DirectoryReference root = context.Project.LocalRootPath;
			LoreSession session = await LoreSync.OpenSessionAsync(cli, root, settings.Lore, logger, context.CancellationToken);

			logger.LogInformation("Comparing the workspace with Lore revision {Number} (CL {Change})...", session.Target.Number, session.Target.Change);
			context.Progress?.Set("Comparing the workspace's files with Lore...", 0.0f);
			IPerforceConnection perforce = context.Perforce;
			LoreCheckResult result = await LoreCheck.RunAsync(session, root, repair, ct => LorePerforceSync.TryGetOpenedPathsAsync(perforce, logger, ct), logger, context.CancellationToken, (paths, ct) => LorePerforceSync.TryGetAlwaysWritablePathsAsync(perforce, context.Project, paths, logger, ct), onPutBack: paths => LoreSync.OnPutBack(context.Project, paths, session.Target.Change), onPutBackFailed: paths => LoreHavePending.RemoveProvisional(context.Project.DataFolder, paths));
			// The files found, for the GUI's log as for the command line's
			foreach (string path in result.NotEdited)
			{
				logger.LogInformation("  changed by Perforce: {Path}", path);
			}
			foreach (string path in result.Extra)
			{
				logger.LogInformation("  added by Perforce: {Path}", path);
			}
			foreach (string path in result.Writable)
			{
				logger.LogInformation("  writable but unchanged and not open: {Path}", path);
			}
			if (result.IsConsistent || result.Repaired)
			{
				LoreCheckState.Record(context.Project.DataFolder, result.Duration);
			}
			if (result.Repaired && session.Target.Change > 0)
			{
				// Perforce's have revision of the files put back has to say what's on disk again
				await LorePerforceSync.RecordPutBackFilesAsync(perforce, context.Project, result.NotEdited.Concat(result.Extra).ToList(), session.Target.Change, logger, context.CancellationToken, settings.Lore);
			}
			return result;
		}

		/// <summary>
		/// Prototype: 'ugs clean' and Clean Workspace in Lore mode, for a workspace keeping Perforce in sync with Lore: rebuilds Perforce's have
		/// table from the disk (<see cref="LorePerforceSync.RebuildHaveTableAsync"/>); no file changes
		/// </summary>
		public static async Task<LorePerforceSyncResult> CleanAsync(LoreCommandContext context)
		{
			UserWorkspaceSettings settings = context.WorkspaceSettings;
			if (!LoreWorkspace.IsLoreMode(settings) || settings.Lore == null)
			{
				throw new LoreCommandException("The workspace syncs through Perforce; this cleans workspaces in Lore mode.");
			}
			return await LorePerforceSync.RebuildHaveTableAsync(context.Perforce, context.Project, settings.Lore, context.Logger, context.CancellationToken, context.Progress);
		}

		/// <summary>
		/// 'ugs switch //stream' and Switch Stream in Lore mode: records the stream the workspace moves to and, for a workspace keeping Perforce
		/// in sync, switches the Perforce client to it as Perforce mode does ('p4 client -s', which leaves the have table as it is); nothing on
		/// disk changes. The next sync moves the files and records every file on the new stream. Switching back to the stream the have table
		/// describes before that sync cancels the switch.
		/// </summary>
		public static async Task<LoreStreamSwitchResult> SwitchStreamAsync(LoreCommandContext context, string streamName)
		{
			UserWorkspaceSettings settings = context.WorkspaceSettings;
			ILogger logger = context.Logger;
			LoreWorkspaceSettings current = settings.Lore ?? new LoreWorkspaceSettings();
			string? currentStream = LoreWorkspace.GetStreamName(settings, context.Project.StreamName);
			if (currentStream != null && !LoreWorkspace.GetDepotName(currentStream).Equals(LoreWorkspace.GetDepotName(streamName), StringComparison.OrdinalIgnoreCase))
			{
				throw new LoreCommandException($"The workspace's Lore mirror ({current.Remote}) only has {LoreWorkspace.GetDepotName(currentStream)} streams; switch the workspace to Perforce mode to use {streamName}.");
			}

			// A stream in the same depot can still be mirrored in another repository
			string? mirrorConflict = LoreWorkspace.GetStreamSwitchMirrorConflict(currentStream, streamName, current.Remote, context.ProjectConfig, context.GlobalSettings.Global.LoreMirrors);
			if (mirrorConflict != null)
			{
				throw new LoreCommandException(mirrorConflict);
			}

			string clientStream = current.ClientStream ?? currentStream ?? streamName;

			// Prototype (LoreSyncedRecords): a workspace that records synced files switches like Perforce mode: the client moves now, and the next
			// sync moves the files and rebuilds the have table for the new stream. Open files would stay open on the old stream, and
			// kept files' bases are the old stream's, so neither may be left.
			bool recordsSyncedFiles = LoreSyncedRecords.IsActive(context.Project.DataFolder) && LoreSyncedRecords.LoadPending(context.Project.DataFolder).RepairChange == 0;

			// Without it the Perforce client would stay on its stream while the disk gets the other one's files; going back to the client's
			// stream is still allowed
			if (!recordsSyncedFiles && !String.Equals(streamName, clientStream, StringComparison.OrdinalIgnoreCase))
			{
				throw new LoreCommandException("Sync the workspace once first: Lore mode starts keeping Perforce in sync with Lore on a sync, and switching streams needs it.");
			}
			bool cancelsPendingSwitch = false;
			bool switchUnfinished = LorePerforceSync.IsClientSwitchUnfinished(context.Project.DataFolder);
			if (recordsSyncedFiles && switchUnfinished)
			{
				// A switch sync that stopped while recording left the client and part of the have table on the stream it was moving to. The
				// client stays there, so the next sync finishes from where that one stopped, whatever the settings say.
				string? actualClientStream = await context.Perforce.GetCurrentStreamAsync(context.CancellationToken);
				if (actualClientStream != null && !String.Equals(actualClientStream, streamName, StringComparison.OrdinalIgnoreCase))
				{
					clientStream = actualClientStream;
				}
			}
			else if (recordsSyncedFiles)
			{
				// Back to the stream the have table and the files are on, before the sync that would move them: nothing moves
				cancelsPendingSwitch = String.Equals(streamName, clientStream, StringComparison.OrdinalIgnoreCase);
			}
			bool movesFiles = !String.Equals(streamName, currentStream, StringComparison.OrdinalIgnoreCase);
			if (movesFiles && !cancelsPendingSwitch)
			{
				HashSet<string>? opened = await LorePerforceSync.TryGetOpenedPathsAsync(context.Perforce, logger, context.CancellationToken);
				if (opened == null)
				{
					throw new LoreCommandException("Couldn't ask Perforce which files are open; try again when it's reachable.");
				}
				if (opened.Count > 0)
				{
					throw new LoreCommandException($"{opened.Count} files are open in Perforce (eg. {opened.First()}): submit, shelve or revert them before switching streams.");
				}
				LoreKeptFiles kept = LoreKeptFiles.Load(context.Project.DataFolder);
				if (kept.BaseChanges.Count > 0)
				{
					throw new LoreCommandException($"{kept.BaseChanges.Count} files keep local edits from an earlier sync (eg. {kept.BaseChanges.Keys.First()}); check them out or revert them before switching streams.");
				}
			}

			// Check the mirror has the branch, and build its changelist index now (the first build reads the branch's recent history)
			string branch = LoreWorkspace.GetMirrorBranch(streamName);
			LoreWorkspaceSettings target = new LoreWorkspaceSettings { Remote = current.Remote, Branch = branch, SharedStore = current.SharedStore, Stream = streamName, AllWrite = current.AllWrite, TakeoverChange = current.TakeoverChange, TakeoverRevision = current.TakeoverRevision, ClientStream = clientStream };
			FileReference executable = LoreCli.FindExecutable() ?? throw new LoreCommandException($"lore.exe was not found on the PATH; set {LoreCli.ExecutableEnvVarName} to its location.");
			LoreCli cli = new LoreCli(executable, null, logger);
			DirectoryReference storeDir = LoreSync.GetSharedStoreDir(context.Project.LocalRootPath, target);
			LoreRevisionIndex index;
			try
			{
				index = await LoreSync.OpenIndexAsync(cli, storeDir, target, logger, context.CancellationToken);
			}
			catch (LoreException ex)
			{
				throw new LoreCommandException($"The Lore mirror has no branch {branch} for {streamName}: {LoreAccess.DescribeFailure(ex, current.Remote) ?? ex.Message}") { LoginRequired = LoreAccess.IsLoginFailure(ex) };
			}
			if (index.Newest == null)
			{
				throw new LoreCommandException($"Lore branch {branch} has no mirrored changelists.");
			}

			settings.Lore = target;
			if (!settings.Save(logger))
			{
				settings.Lore = current;
				throw new LoreCommandException("Couldn't save the workspace's settings (see the log), so the stream wasn't switched; nothing else was changed.");
			}
			LoreWorkspaceBackup.Save(context.Project.LocalRootPath, logger);
			int newestChange = index.Newest.Value.Change;
			if (recordsSyncedFiles)
			{
				// The settings go first: until the client has moved, a sync sees the pending switch it has always handled
				bool clientMoved = false;
				if (!switchUnfinished)
				{
					LoreSync.FaultPoint("switch_before_client");
					try
					{
						string? actualClientStream = await context.Perforce.GetCurrentStreamAsync(context.CancellationToken);
						if (!String.Equals(actualClientStream, streamName, StringComparison.OrdinalIgnoreCase))
						{
							await context.Perforce.SwitchClientToStreamAsync(streamName, SwitchClientOptions.None, context.CancellationToken);
						}
						clientMoved = true;
					}
					catch (PerforceException ex)
					{
						logger.LogWarning("Perforce couldn't switch the client to {StreamName} ({Message}); the next sync moves it.", streamName, ex.Message);
					}
				}
				if (cancelsPendingSwitch)
				{
					logger.LogInformation("Switched back to stream {StreamName}, which Perforce's have table and the files are still on: the pending switch is cancelled and nothing moves.", streamName);
				}
				else
				{
					logger.LogInformation("Switched to stream {StreamName} (Lore branch {Branch}, mirrored up to CL {Change}). As in Perforce mode, the files move on the next sync, which also records every file in Perforce's have table.", streamName, branch, newestChange);
				}
				return new LoreStreamSwitchResult(streamName, newestChange, cancelsPendingSwitch, clientMoved);
			}
			if (movesFiles)
			{
				// Perforce's records are set from the disk only once the next sync has moved the files back (WorkspaceUpdate, SwitchToPerforceAsync)
				LorePerforceSync.SetBranchMovePending(context.Project.DataFolder, true);
			}
			logger.LogInformation("Switched back to stream {StreamName} (Lore branch {Branch}, mirrored up to CL {Change}), the Perforce client's; the next sync moves the files.", streamName, branch, newestChange);
			return new LoreStreamSwitchResult(streamName, newestChange, false, false);
		}
	}

	/// <summary>
	/// What <see cref="LoreModeCommands.SwitchStreamAsync"/> recorded
	/// </summary>
	/// <param name="Stream">The stream the workspace is now on (once the next sync has moved the files)</param>
	/// <param name="NewestChange">The newest changelist the Lore mirror has on that stream</param>
	/// <param name="Cancelled">The switch went back to the stream the files and Perforce's have table are on: nothing moves on the next sync</param>
	/// <param name="ClientMoved">The Perforce client is on <paramref name="Stream"/></param>
	public record class LoreStreamSwitchResult(string Stream, int NewestChange, bool Cancelled, bool ClientMoved);
}
