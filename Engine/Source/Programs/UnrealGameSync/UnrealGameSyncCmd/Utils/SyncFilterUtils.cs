// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
			// Shared with the GUI and Lore mode's commands, which must describe the same files
			List<SyncFilterLine> combinedSyncFilter = WorkspaceSyncInputs.ReadSyncFilterLines(workspaceSettings, contextUserProjectSettings, userSettings, projectConfig, projectIdentifier);
			GlobalSettingsFile.SaveSyncFilterFile(workspaceSettings.RootDir, combinedSyncFilter, logger);
			return combinedSyncFilter.Select(x => x.Line).ToArray();
		}
	}
}
