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
using UnrealGameSync.Lore;

using UserErrorException = UnrealGameSyncCmd.Exceptions.UserErrorException;

namespace UnrealGameSyncCmd.Commands
{
	internal class LoreIndexCommandOptions
	{
		[CommandLine("-Remote=")]
		public string? Remote { get; set; }

		[CommandLine("-Branch=")]
		public string? Branch { get; set; }

		[CommandLine("-Store=")]
		public string? Store { get; set; }

		[CommandLine("-Stream=")]
		public string? Stream { get; set; }

		[CommandLine("-Rebuild")]
		public bool Rebuild { get; set; }

		[CommandLine("-Extend=")]
		public int Extend { get; set; }

		[CommandLine("-Lookup=")]
		public int Lookup { get; set; }

		// Refresh as a sync to this changelist would: far behind, only down to it
		[CommandLine("-Target=")]
		public int Target { get; set; }

		// Read the part of the history a refresh left unread
		[CommandLine("-FillGap")]
		public bool FillGap { get; set; }

		[CommandLine("-Verify")]
		public bool Verify { get; set; }
	}

	/// <summary>
	/// Builds or refreshes the changelist-to-revision index for a Lore mirror branch (in a bare monitor instance under the UGS data folder),
	/// optionally resolving a changelist or checking the index against the Perforce stream's submitted changes.
	/// </summary>
	internal class LoreIndexCommand : Command
	{
		public override async Task ExecuteAsync(CommandContext context)
		{
			ILogger logger = context.Logger!;

			LoreIndexCommandOptions options = new LoreIndexCommandOptions();
			context.Arguments!.ApplyTo(options);
			context.Arguments.CheckAllArgumentsUsed();

			FileReference executable = LoreCli.FindExecutable() ?? throw new UserErrorException("lore.exe was not found on the PATH; set {EnvVar} to its location.", LoreCli.ExecutableEnvVarName);
			LoreCli cli = new LoreCli(executable, null, logger);

			// Same monitor instance and index as Lore-mode syncs of this workspace use (the workspace's shared store)
			LoreWorkspaceSettings loreSettings = context.UserWorkspaceSettings?.Lore ?? new LoreWorkspaceSettings();
			string stream = options.Stream ?? context.ProjectInfo?.StreamName ?? throw new UserErrorException("Pass -Stream=<stream>: there is no workspace to take it from.");
			string remote = options.Remote ?? LoreWorkspace.GetRemote(context.UserWorkspaceSettings, stream, context.ProjectConfig, context.UserSettings?.Global.LoreMirrors)
				?? throw new UserErrorException("No Lore mirror is configured for {Stream}; pass -Remote=<mirror>.", stream);
			loreSettings = new LoreWorkspaceSettings { Remote = remote, Branch = options.Branch ?? loreSettings.Branch, SharedStore = options.Store ?? loreSettings.SharedStore };
			DirectoryReference workspaceRoot = context.ProjectInfo?.LocalRootPath ?? DirectoryReference.GetCurrentDirectory();
			DirectoryReference storeDir = LoreSync.GetSharedStoreDir(workspaceRoot, loreSettings);

			Stopwatch timer = Stopwatch.StartNew();
			LoreRevisionIndex index = await LoreSync.OpenIndexAsync(cli, storeDir, loreSettings, logger, CancellationToken.None, (options.Target > 0) ? options.Target : null);
			logger.LogInformation("Opened and refreshed the index for {Remote} ({Branch}) in store {Store} in {Time:n1}s", loreSettings.Remote, loreSettings.Branch, storeDir, timer.Elapsed.TotalSeconds);
			if (options.FillGap && index.HasGap)
			{
				timer.Restart();
				await index.FillGapAsync(null, Int32.MaxValue, CancellationToken.None);
				logger.LogInformation("Read the rest of the history in {Time:n1}s", timer.Elapsed.TotalSeconds);
			}
			if (options.Rebuild)
			{
				timer.Restart();
				await index.RebuildAsync(CancellationToken.None);
				logger.LogInformation("Rebuilt index in {Time:n1}s", timer.Elapsed.TotalSeconds);
			}

			if (options.Extend > 0)
			{
				timer.Restart();
				bool covered = await index.ExtendAsync(options.Extend, 50000, CancellationToken.None);
				logger.LogInformation("Extended index to CL {Change} in {Time:n1}s: {Result}", options.Extend, timer.Elapsed.TotalSeconds, covered ? "covered" : "not covered");
			}

			logger.LogInformation("Index: {Count} changelists, CL {Oldest} to {Newest}", index.Count, index.Oldest?.Change, index.Newest?.Change);
			if (index.GapStart is int gapStart)
			{
				logger.LogInformation("  not read yet: the history between CL {Below} and CL {Above} (read by lookups in it, or by the GUI while idle)", index.Entries[gapStart - 1].Change, index.Entries[gapStart].Change);
			}

			if (options.Lookup > 0)
			{
				// As a sync resolves it: older history and the unread part are read as needed
				timer.Restart();
				LoreIndexEntry? resolved = await LoreSync.ResolveChangeAsync(index, options.Lookup, CancellationToken.None);
				logger.LogInformation("Looked up CL {Change} in {Time:n1}s", options.Lookup, timer.Elapsed.TotalSeconds);
				if (resolved is LoreIndexEntry entry)
				{
					logger.LogInformation("CL {Change} -> revision {Number} {Signature} (mirrors CL {Mirrored}{Exact})", options.Lookup, entry.Number, entry.Signature, entry.Change, (entry.Change == options.Lookup) ? "" : ", nearest at or below");
				}
				else
				{
					logger.LogInformation("CL {Change} has no mirrored revision{Newer}", options.Lookup, index.IsNewerThanMirror(options.Lookup) ? $" (the mirror is at CL {index.Newest?.Change})" : "");
				}
			}

			if (options.Verify && index.Oldest != null && index.Newest != null)
			{
				IPerforceConnection perforce = context.PerforceClient!;
				List<ChangesRecord> changes = await perforce.GetChangesAsync(ChangesOptions.None, -1, ChangeStatus.Submitted, $"{stream}/...@{index.Oldest.Value.Change},{index.Newest.Value.Change}");
				HashSet<int> p4Changes = new HashSet<int>(changes.Select(x => x.Number));
				HashSet<int> indexed = new HashSet<int>(index.Entries.Select(x => x.Change));

				List<ChangesRecord> missing = changes.Where(x => !indexed.Contains(x.Number) && !index.IsInGap(x.Number)).OrderBy(x => x.Number).ToList();
				List<int> extra = indexed.Where(x => !p4Changes.Contains(x)).OrderBy(x => x).ToList();
				logger.LogInformation("Verify against {Stream}: {P4} submitted changelists in range, {Indexed} indexed, {Missing} not mirrored, {Extra} indexed but not submitted to the stream", stream, p4Changes.Count, indexed.Count, missing.Count, extra.Count);
				foreach (ChangesRecord change in missing.Take(10))
				{
					logger.LogInformation("  not mirrored: CL {Change} by {User}: {Description}", change.Number, change.User, change.Description.Split('\n')[0].Trim());
				}
				foreach (int change in extra.Take(10))
				{
					logger.LogInformation("  extra: CL {Change}", change);
				}
			}
		}
	}
}
