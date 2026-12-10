// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealGameSync;
using UnrealGameSync.Lore;

using FileFilter = UnrealGameSync.FileFilter;
using FileFilterType = UnrealGameSync.FileFilterType;

namespace UnrealGameSyncCmd.Commands
{
	internal class LoreViewCommandOptions
	{
		[CommandLine("-Output=")]
		public string? Output { get; set; }

		[CommandLine("-Check=")]
		public string? Check { get; set; }

		[CommandLine("-CheckOutput=")]
		public string? CheckOutput { get; set; }

		[CommandLine("-Verbose")]
		public bool Verbose { get; set; }

		[CommandLine("-Binaries")]
		public bool Binaries { get; set; }
	}

	/// <summary>
	/// Prints the Lore view equivalent to the current workspace's sync paths and sync filter. With -Check=&lt;file&gt; (one
	/// repository-relative path per line), compares UGS's own filtering with the generated view for every path.
	/// </summary>
	internal class LoreViewCommand : Command
	{
		public override async Task ExecuteAsync(CommandContext context)
		{
			ILogger logger = context.Logger!;
			UserWorkspaceSettings settings = context.UserWorkspaceSettings!;
			UserProjectSettings projectSettings = context.UserProjectSettings!;
			GlobalSettingsFile userSettings = context.UserSettings!;
			ProjectInfo projectInfo = context.ProjectInfo!;
			ConfigFile projectConfig = context.ProjectConfig!;
			WorkspaceStateWrapper state = context.WorkspaceState!;

			LoreViewCommandOptions options = new LoreViewCommandOptions();
			context.Arguments!.ApplyTo(options);
			context.Arguments.CheckAllArgumentsUsed();

			// The same filter and view as a sync (with -Binaries, as 'ugs sync -Binaries' adds the precompiled binaries' filter)
			List<string> syncFilter = WorkspaceSyncInputs.ReadSyncFilter(settings, projectSettings, userSettings, projectConfig, state.Current.ProjectIdentifier).ToList();
			if (options.Binaries && ConfigUtils.TryGetProjectSetting(projectConfig, state.Current.ProjectIdentifier, "ZippedBinariesSyncFilter", out string? zippedBinariesSyncFilter))
			{
				syncFilter.AddRange(zippedBinariesSyncFilter.Split('\n').Select(x => x.Trim()).Where(x => x.Length > 0));
			}
			WorkspaceUpdateOptions updateOptions = WorkspaceUpdateOptions.Sync | WorkspaceUpdateContext.GetOptionsFromConfig(userSettings.Global, settings);
			List<string> syncPaths = WorkspaceUpdate.GetRelativeSyncPaths(projectInfo, updateOptions, syncFilter, new HashSet<string>(), new HashSet<string>());
			List<string> view = LoreSync.BuildView(syncPaths, syncFilter, updateOptions);

			logger.LogInformation("Sync paths ({Count}): {Paths}", syncPaths.Count, String.Join(" ", syncPaths));
			logger.LogInformation("Sync filter: {Count} rules; view: {Lines} lines", syncFilter.Count, view.Count);
			if (options.Verbose)
			{
				foreach (string rule in syncFilter)
				{
					logger.LogInformation("  filter: {Rule}", rule);
				}
			}
			if (options.Output != null)
			{
				FileReference outputFile = new FileReference(options.Output);
				await FileReference.WriteAllTextAsync(outputFile, LoreViewBuilder.Format(view));
				logger.LogInformation("Wrote {File}", outputFile);
			}
			else
			{
				foreach (string line in view)
				{
					logger.LogInformation("{Line}", line);
				}
			}

			if (options.Check != null)
			{
				// What WorkspaceUpdate transfers: files under the sync paths that pass the transfer filter
				FileFilter syncPathsFilter = new FileFilter(FileFilterType.Exclude);
				foreach (string syncPath in syncPaths)
				{
					syncPathsFilter.Include(syncPath);
				}
				FileFilter transferFilter = WorkspaceUpdate.CreateTransferFilter(WorkspaceUpdate.CreateSyncFileFilter(syncFilter), updateOptions);
				LoreViewMatcher matcher = new LoreViewMatcher(view);

				int total = 0;
				int included = 0;
				List<string> mismatches = new List<string>();
				List<string> selected = new List<string>();
				foreach (string rawPath in await File.ReadAllLinesAsync(options.Check))
				{
					string path = rawPath.Trim().Replace('\\', '/').TrimStart('/');
					if (path.Length == 0)
					{
						continue;
					}
					total++;

					bool ugs = syncPathsFilter.Matches("/" + path) && transferFilter.Matches("/" + path);
					bool lore = matcher.Matches(path);
					if (ugs)
					{
						included++;
						selected.Add(path);
					}
					if (ugs != lore)
					{
						mismatches.Add($"{(ugs ? "UGS only " : "Lore only")}: {path}");
					}
				}
				logger.LogInformation("Checked {Total} paths: {Included} selected by UGS, {Mismatches} disagreements", total, included, mismatches.Count);
				foreach (string mismatch in mismatches.Take(50))
				{
					logger.LogInformation("  {Mismatch}", mismatch);
				}
				if (options.CheckOutput != null)
				{
					await File.WriteAllLinesAsync(options.CheckOutput, selected);
				}
			}
		}
	}
}
