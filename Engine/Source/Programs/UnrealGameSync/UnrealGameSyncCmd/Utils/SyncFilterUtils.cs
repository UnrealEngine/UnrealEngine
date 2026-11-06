// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using Microsoft.Extensions.Logging;
using UnrealGameSync;

namespace UnrealGameSyncCmd.Utils
{
	internal static class SyncFilterUtils
	{
		internal static string[] ReadSyncFilter(
			UserWorkspaceSettings workspaceSettings, 
			UserProjectSettings contextUserProjectSettings,
			GlobalSettingsFile userSettings,
			ConfigFile projectConfig,
			string projectIdentifier,
			ILogger logger)
		{
			Dictionary<Guid, WorkspaceSyncCategory> syncCategories = ConfigUtils.GetSyncCategories(projectConfig);
			
			// check if any category is from the role
			IDictionary<string, Preset> roles = ConfigUtils.GetPresets(projectConfig, projectIdentifier);
			if (roles.TryGetValue(contextUserProjectSettings.Preset, out Preset? role))
			{
				foreach (RoleCategory roleCategory in role.Categories.Values)
				{
					if (syncCategories.TryGetValue(roleCategory.Id, out WorkspaceSyncCategory? category))
					{
						category.Enable = roleCategory.Enabled;
					}
				}
			}

			ConfigSection? perforceSection = projectConfig.FindSection("Perforce");

			List<SyncFilterLine> combinedSyncFilter = GlobalSettingsFile.GetCombinedSyncFilterLines(syncCategories, contextUserProjectSettings.Preset, roles, userSettings.Global.Filter, workspaceSettings.Filter, perforceSection);
			GlobalSettingsFile.SaveSyncFilterFile(workspaceSettings.RootDir, combinedSyncFilter, logger);
			return combinedSyncFilter.Select(x => x.Line).ToArray();
		}
	}
}
