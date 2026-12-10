// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;

using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using UnrealGameSync;
using UnrealGameSync.Lore;
using UnrealGameSyncCmd.Utils;

using UserErrorException = UnrealGameSyncCmd.Exceptions.UserErrorException;

namespace UnrealGameSyncCmd.Commands
{
	internal class SyncCommandOptions
	{
		[CommandLine("-Clean")]
		public bool Clean { get; set; }

		[CommandLine("-Build")]
		public bool Build { get; set; }

		[CommandLine("-Binaries")]
		public bool Binaries { get; set; }

		[CommandLine("-NoGPF", Value = "false")]
		[CommandLine("-NoProjectFiles", Value = "false")]
		public bool ProjectFiles { get; set; } = true;

		[CommandLine("-Clobber")]
		public bool Clobber { get; set; }

		[CommandLine("-Refilter")]
		public bool Refilter { get; set; }

		[CommandLine("-Only")]
		public bool SingleChange { get; set; }

		// Overrides Perforce.UseFastSync from the global settings for this one sync, so a front end can offer
		// it as a per-sync choice without writing to settings shared with the WinForms client.
		[CommandLine("-FastSync", Value = "true")]
		[CommandLine("-NoFastSync", Value = "false")]
		public bool? FastSync { get; set; }

		// Overrides Perforce.LimitMap and the deployment default for this one sync: Off, Conservative or Aggressive.
		[CommandLine("-LimitMap")]
		public string? LimitMap { get; set; }

		[CommandLine("-ArchiveSources", ListSeparator = ';')]
		public List<string> ArchiveSources { get; set; } = new List<string>();

		// Picks a precompiled binaries channel by name (eg. "Editor (Cloud)"), the way the GUI's binaries menu does, instead of the first
		// editor channel found.
		[CommandLine("-ArchiveChannel")]
		public string? ArchiveChannel { get; set; }

		// Lists the precompiled binaries channels and the changes they have builds for, then exits without syncing
		[CommandLine("-ListArchives")]
		public bool ListArchives { get; set; }
	}

	internal class SyncCommand : Command
	{
		private static async Task<bool> IsCodeChangeAsync(IPerforceConnection perforce, int change)
		{
			DescribeRecord describeRecord = await perforce.DescribeAsync(change);
			return IsCodeChange(describeRecord);
		}

		private static bool IsCodeChange(DescribeRecord describeRecord)
		{
			foreach (DescribeFileRecord file in describeRecord.Files)
			{
				if (PerforceUtils.CodeExtensions.Any(extension => file.DepotFile.EndsWith(extension, StringComparison.OrdinalIgnoreCase)))
				{
					return true;
				}
			}
			return false;
		}

		public override async Task ExecuteAsync(CommandContext context)
		{
			ILogger logger = context.Logger!;
			UserSettings? globalSettings = context.GlobalSettings;
			UserProjectSettings projectSettings = context.UserProjectSettings!;
			UserWorkspaceSettings settings = context.UserWorkspaceSettings!;
			IPerforceConnection perforceClient = context.PerforceClient!;
			WorkspaceStateWrapper state = context.WorkspaceState!;
			ProjectInfo projectInfo = context.ProjectInfo!;
			ConfigFile projectConfig = context.ProjectConfig!;
			GlobalSettingsFile userSettings = context.UserSettings!;

			context.Arguments!.TryGetPositionalArgument(out string? changeString);
			changeString ??= "latest";

			SyncCommandOptions syncOptions = new SyncCommandOptions();
			context.Arguments.ApplyTo(syncOptions);
			context.Arguments.CheckAllArgumentsUsed();

			bool syncLatest = String.Equals(changeString, "latest", StringComparison.OrdinalIgnoreCase);

			int change;
			if (!Int32.TryParse(changeString, out change))
			{
				if (syncLatest)
				{
					List<ChangesRecord> changes = await perforceClient.GetChangesAsync(ChangesOptions.None, 1, ChangeStatus.Submitted, $"//{settings.ClientName}/...");
					change = changes[0].Number;

					// In Lore mode the latest is the newest changelist the mirror has
					if (LoreWorkspace.IsLoreMode(settings))
					{
						try
						{
							int? mirrored = await LoreSync.GetNewestMirroredChangeAsync(projectInfo.LocalRootPath, settings.Lore ?? new LoreWorkspaceSettings(), logger, CancellationToken.None);
							if (mirrored != null && mirrored.Value < change)
							{
								logger.LogInformation("Syncing to CL {Mirrored}, the newest in the Lore mirror (Perforce is at CL {Latest}).", mirrored.Value, change);
								change = mirrored.Value;
							}
						}
						catch (LoreException ex)
						{
							logger.LogWarning("Couldn't read the Lore mirror's newest changelist ({Message}); syncing to CL {Change}.", ex.Message, change);
						}
					}
				}
				else
				{
					throw new UserErrorException("Unknown change type for sync '{Change}'", changeString);
				}
			}

			WorkspaceUpdateOptions options = syncOptions.SingleChange ? WorkspaceUpdateOptions.SyncSingleChange : WorkspaceUpdateOptions.Sync;
			if (syncOptions.Clean)
			{
				options |= WorkspaceUpdateOptions.Clean;
			}
			if (syncOptions.Build)
			{
				options |= WorkspaceUpdateOptions.Build;
			}
			if (syncOptions.ProjectFiles)
			{
				options |= WorkspaceUpdateOptions.GenerateProjectFiles;
			}
			if (syncOptions.Clobber)
			{
				options |= WorkspaceUpdateOptions.Clobber;
			}
			if (syncOptions.Refilter)
			{
				options |= WorkspaceUpdateOptions.Refilter;
			}
			options |= WorkspaceUpdateContext.GetOptionsFromConfig(userSettings.Global, settings);
			options |= WorkspaceUpdateOptions.RemoveFilteredFiles;

			// After GetOptionsFromConfig so the command line wins over Perforce.UseFastSync.
			if (syncOptions.FastSync == true)
			{
				options |= WorkspaceUpdateOptions.FastSync;
			}
			else if (syncOptions.FastSync == false)
			{
				options &= ~WorkspaceUpdateOptions.FastSync;
			}

			// add the base content for uefn projects
			if (projectInfo.IsUEFNProject && settings.SyncBaseContent)
			{
				options |= WorkspaceUpdateOptions.SyncBaseContent;
			}

			using WorkspaceLock? workspaceLock = CreateWorkspaceLock(settings.RootDir);
			if (workspaceLock != null && !await workspaceLock.TryAcquireAsync())
			{
				logger.LogError("Another process is already syncing this workspace.");
				return;
			}

			string[] syncFilter = SyncFilterUtils.ReadSyncFilter(settings, projectSettings, userSettings, projectConfig, state.Current.ProjectIdentifier, logger);

			WorkspaceUpdateContext updateContext = new WorkspaceUpdateContext(context.ServiceProvider, globalSettings, settings, projectSettings, change, options, BuildConfig.Development, syncFilter, projectSettings.BuildSteps, null);
			updateContext.PerforceSyncOptions = userSettings.Global.Perforce;
			if (syncOptions.LimitMap != null)
			{
				if (!Enum.TryParse(syncOptions.LimitMap, true, out LimitMapMode limitMapMode) || !Enum.IsDefined(limitMapMode))
				{
					throw new UserErrorException($"Invalid value '{syncOptions.LimitMap}' for -LimitMap. Use Off, Conservative or Aggressive.");
				}

				// A copy, so the override is not written back to the user's settings
				updateContext.PerforceSyncOptions = userSettings.Global.Perforce.Clone();
				updateContext.PerforceSyncOptions.LimitMap = limitMapMode;
			}

			if (syncOptions.Binaries || syncOptions.ListArchives)
			{
				if (context.UserProjectSettings != null && context.UserProjectSettings.ArchivesDeactivated)
				{
					logger.LogWarning("Binaries sync is deactivated in the project settings.");
					if (syncOptions.ListArchives)
					{
						// Nothing to list, and not a reason to sync the workspace
						return;
					}
				}
				else
				{
					HashSet<string> archiveSources = BaseArchive.DefaultArchiveSources;
					if (syncOptions.ArchiveSources.Any())
					{
						archiveSources = syncOptions.ArchiveSources.ToHashSet(StringComparer.OrdinalIgnoreCase);
					}

					List<BaseArchiveChannel> archives;
					using (EpicGames.Perforce.PerfTraceScope traceChannels = EpicGames.Perforce.PerfTrace.Phase("archive_channels", ("sources", String.Join(";", archiveSources))))
					{
						archives = await BaseArchive.EnumerateChannelsAsync(perforceClient, context.HordeClient, context.CloudStorage, projectConfig, state.Current.ProjectIdentifier, archiveSources, CancellationToken.None);
						traceChannels.Set("channels", archives.Select(x => $"{x.Name} [{x.GetType().Name}, {x.ChangeNumberToArchive.Count} builds, newest {(x.ChangeNumberToArchive.Count > 0 ? x.ChangeNumberToArchive.Keys.Max() : 0)}]").ToList());
					}

					if (syncOptions.ListArchives)
					{
						foreach (BaseArchiveChannel channel in archives)
						{
							logger.LogInformation("{Name} ({Type}, {Impl}): {Count} builds", channel.Name, channel.Type, channel.GetType().Name, channel.ChangeNumberToArchive.Count);
							foreach ((int changeNumber, IArchive archive) in channel.ChangeNumberToArchive)
							{
								logger.LogInformation("  {Change} {Key}", changeNumber, archive.Key);
							}
						}
						return;
					}

					BaseArchiveChannel? editorArchiveInfo;
					if (syncOptions.ArchiveChannel != null)
					{
						editorArchiveInfo = archives.FirstOrDefault(x => x.Type == IArchiveChannel.EditorArchiveType && String.Equals(x.Name, syncOptions.ArchiveChannel, StringComparison.OrdinalIgnoreCase));
						if (editorArchiveInfo == null)
						{
							throw new UserErrorException("No editor archive channel named '{Name}' (available: {Channels})", syncOptions.ArchiveChannel, String.Join(", ", archives.Select(x => x.Name)));
						}
					}
					else
					{
						editorArchiveInfo = archives.FirstOrDefault(x => x.Type == IArchiveChannel.EditorArchiveType);
					}
					if (editorArchiveInfo == null)
					{
						throw new UserErrorException("No editor archives found for project");
					}
					logger.LogInformation("Using precompiled binaries channel '{Name}'", editorArchiveInfo.Name);

					KeyValuePair<int, IArchive> revision = editorArchiveInfo.ChangeNumberToArchive.LastOrDefault(x => x.Key <= change);
					if (revision.Key == 0)
					{
						throw new UserErrorException($"No editor archives found for CL {change}");
					}

					if (revision.Key < change)
					{
						int lastChange = revision.Key;

						List<ChangesRecord> changeRecords = await perforceClient.GetChangesAsync(ChangesOptions.None, 1, ChangeStatus.Submitted, $"//{settings.ClientName}/...@{revision.Key + 1},{change}");
						foreach (ChangesRecord changeRecord in changeRecords.OrderBy(x => x.Number))
						{
							if (await IsCodeChangeAsync(perforceClient, changeRecord.Number))
							{
								if (syncLatest)
								{
									updateContext.ChangeNumber = lastChange;
								}
								else
								{
									throw new UserErrorException($"No editor binaries found for CL {change} (last archive at CL {revision.Key}, but CL {changeRecord.Number} is a code change)");
								}
								break;
							}
							change = changeRecord.Number;
						}
					}

					updateContext.Options |= WorkspaceUpdateOptions.SyncArchives;
					updateContext.ArchiveTypeToArchive[IArchiveChannel.EditorArchiveType] = revision.Value;

					// Match the GUI (WorkspaceControl.StartWorkspaceUpdate): syncing precompiled binaries applies the project's
					// ZippedBinariesSyncFilter and never generates project files or builds.
					if (ConfigUtils.TryGetProjectSetting(projectConfig, state.Current.ProjectIdentifier, "ZippedBinariesSyncFilter", out string? zippedBinariesSyncFilter))
					{
						updateContext.SyncFilter.AddRange(zippedBinariesSyncFilter.Split('\n').Select(x => x.Trim()).Where(x => x.Length > 0));
					}
					updateContext.Options &= ~(WorkspaceUpdateOptions.Build | WorkspaceUpdateOptions.GenerateProjectFiles | WorkspaceUpdateOptions.OpenSolutionAfterSync);
				}
			}

			// additional paths to sync
			updateContext.AdditionalPathsToSync = ConfigUtils.GetAdditionalPathsToSync(projectConfig);

			// base content paths
			if (settings.SyncBaseContent && projectInfo.IsUEFNProject)
			{
				updateContext.BaseContentPaths = ConfigUtils.GetBaseContentPaths(projectConfig, projectInfo.ProjectIdentifier);
			}

			WorkspaceUpdate update = new WorkspaceUpdate(updateContext);

			// The GUI polls WorkspaceUpdate.Progress in process, so on the command line the file counts are
			// never visible. Echo them as they change to give callers real progress to read.
			using CancellationTokenSource progressCancellation = new CancellationTokenSource();
			Task progressTask = ReportProgressAsync(update, logger, progressCancellation.Token);

			WorkspaceUpdateResult result;
			string message;
			try
			{
				(result, message) = await update.ExecuteAsync(perforceClient.Settings, projectInfo, state, context.Logger!, CancellationToken.None);
			}
			finally
			{
				// A sync throws often enough - dropped connection, not logged in - and without this the
				// reporter is left running while the 'using' disposes the source it is waiting on, so its
				// next Task.Delay raises ObjectDisposedException into a task nobody observes.
				await progressCancellation.CancelAsync();
				await progressTask;

				// The summary's last line again, behind a fixed prefix like the progress lines, so that tools reading this output (such as
				// UnrealGameSyncUi) can find it without depending on its wording. Also written when the update failed.
				if (update.SummaryLine != null)
				{
					logger.LogInformation("summary> {SummaryLine}", update.SummaryLine);
				}
			}
			if (result == WorkspaceUpdateResult.FilesToClobber)
			{
				logger.LogWarning("The following files are modified in your workspace:");
				foreach (string file in updateContext.ClobberFiles.Keys.OrderBy(x => x))
				{
					logger.LogWarning("  {File}", file);
				}
				logger.LogWarning("Use -Clobber to overwrite");
			}

			state.Modify(x => x.SetLastSyncState(result, updateContext, message));

			if (result != WorkspaceUpdateResult.Success)
			{
				throw new UserErrorException("{Message} (Result: {Result})", message, result);
			}
		}

		static WorkspaceLock? CreateWorkspaceLock(DirectoryReference rootDir)
		{
			if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
			{
				return new WorkspaceLock(rootDir);
			}
			else
			{
				return null;
			}
		}

		// A trailing running count, "(93,487)", and a done/total count, "(1,234/5,678)"
		static readonly Regex s_runningCount = new Regex(@"\s*\([\d,]+\)$");
		static readonly Regex s_doneOfTotal = new Regex(@"\([\d,]+/[\d,]+\)");

		/// <summary>
		/// Polls the update's progress and logs it, followed by the percentage and the time since the update started. Lines with a
		/// done/total count, such as "Syncing files... (1,234/5,678)", are logged whenever they change; other phases are logged once.
		/// </summary>
		private static async Task ReportProgressAsync(WorkspaceUpdate update, ILogger logger, CancellationToken cancellationToken)
		{
			string lastMessage = String.Empty;
			string lastPhase = String.Empty;
			while (!cancellationToken.IsCancellationRequested)
			{
				try
				{
					await Task.Delay(TimeSpan.FromSeconds(2.0), cancellationToken);
				}
				catch (OperationCanceledException)
				{
					break;
				}

				Tuple<string, float> current = update.Progress.Current;
				if (String.IsNullOrEmpty(current.Item1) || String.Equals(current.Item1, lastMessage, StringComparison.Ordinal))
				{
					continue;
				}

				// Lines with a done/total count (the file transfer) are printed whenever they change, as before; readers such as
				// UnrealGameSyncUi follow them. A count that only goes up (records arriving) is printed once per phase.
				string phase = s_runningCount.Replace(current.Item1, String.Empty);
				bool hasTotal = s_doneOfTotal.IsMatch(current.Item1);
				if (!hasTotal && String.Equals(phase, lastPhase, StringComparison.Ordinal))
				{
					continue;
				}

				lastMessage = current.Item1;
				lastPhase = phase;

				// Only phases that know their total report a fraction; for the others the stored fraction is just whatever was set
				// last, so a percentage would read as "0% done" when nothing is known
				if (hasTotal)
				{
					logger.LogInformation("progress> {Message} [{Percent:n0}%] [{Elapsed}]", current.Item1, current.Item2 * 100.0f, WorkspaceUpdate.FormatElapsed(update.Elapsed));
				}
				else
				{
					logger.LogInformation("progress> {Message} [{Elapsed}]", current.Item1, WorkspaceUpdate.FormatElapsed(update.Elapsed));
				}
			}
		}
	}
}
