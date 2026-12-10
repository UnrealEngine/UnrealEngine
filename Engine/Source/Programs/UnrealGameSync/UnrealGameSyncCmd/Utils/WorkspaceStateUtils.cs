// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using System.Threading.Tasks;

using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using UnrealGameSync;
using UnrealGameSync.Lore;

namespace UnrealGameSyncCmd.Utils
{
	internal static class WorkspaceStateUtils
	{
		public static async Task<WorkspaceStateWrapper> ReadWorkspaceState(IPerforceConnection perforceClient, UserWorkspaceSettings settings, GlobalSettingsFile userSettings, ILogger logger)
		{
			WorkspaceStateWrapper state = userSettings.FindOrAddWorkspaceState(settings);

			// Lore mode follows the stream its settings record: a Lore stream switch moves the Perforce client before the files
			if (LoreWorkspace.IsLoreMode(settings))
			{
				if (state.Current.SettingsTimeUtc != settings.LastModifiedTimeUtc)
				{
					logger.LogDebug("Updating state due to modified settings timestamp");
					ProjectInfo loreInfo = await LoreWorkspace.CreateProjectInfoAsync(settings, state.Current.StreamName, CancellationToken.None);
					state.Modify(x => x.UpdateCachedProjectInfo(loreInfo, settings.LastModifiedTimeUtc));
				}
				return state;
			}

			// The workspace can be switched to another stream without the settings changing ('ugs switch', P4V), so compare the stream too
			string? previousStreamName = state.Current.StreamName;
			string? streamName = await perforceClient.GetCurrentStreamAsync(CancellationToken.None);
			bool streamChanged = !String.Equals(streamName, previousStreamName, StringComparison.OrdinalIgnoreCase);

			if (streamChanged || state.Current.SettingsTimeUtc != settings.LastModifiedTimeUtc)
			{
				logger.LogDebug("Updating state due to modified settings timestamp or stream");
				ProjectInfo info = await ProjectInfo.CreateAsync(perforceClient, settings, CancellationToken.None);
				state.Modify(x =>
				{
					x.UpdateCachedProjectInfo(info, settings.LastModifiedTimeUtc);
					if (streamChanged)
					{
						// The synced changelists belong to the previous stream. Forgetting them, as the GUI does, keeps the next sync from trusting
						// them (Fast Sync would otherwise only look at changes since then, and miss the files that differ between the streams).
						x.CurrentChangeNumber = -1;
						x.CurrentCodeChangeNumber = -1;
						x.PendingSyncCompletion = null;
					}
				});
				if (streamChanged && previousStreamName != null)
				{
					logger.LogInformation("Workspace switched from {PreviousStream} to {Stream}; the next sync will check the whole workspace.", previousStreamName, streamName ?? "no stream");
				}
			}
			return state;
		}
	}
}
