// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;

namespace UnrealGameSync
{
	/// <summary>
	/// The files a workspace's syncs cover, worked out from its settings the way 'ugs sync' does (and the GUI, whose sync filter is the same
	/// combination of settings): the combined sync filter, the options that shape what's synced, and the sync paths. Lore mode's view of
	/// the workspace has to describe exactly these files.
	/// </summary>
	public sealed class WorkspaceSyncInputs
	{
		/// <summary>
		/// Combined sync filter
		/// </summary>
		public List<string> SyncFilter { get; }

		/// <summary>
		/// Sync options (those from the settings)
		/// </summary>
		public WorkspaceUpdateOptions Options { get; }

		/// <summary>
		/// Paths synced, relative to the workspace root (see <see cref="WorkspaceUpdate.GetRelativeSyncPaths"/>)
		/// </summary>
		public List<string> RelativeSyncPaths { get; }

		WorkspaceSyncInputs(List<string> syncFilter, WorkspaceUpdateOptions options, List<string> relativeSyncPaths)
		{
			SyncFilter = syncFilter;
			Options = options;
			RelativeSyncPaths = relativeSyncPaths;
		}

		/// <summary>
		/// The combined sync filter of a workspace: the project's sync categories as the user's preset, global and workspace settings enable
		/// them, plus the views of each
		/// </summary>
		public static string[] ReadSyncFilter(UserWorkspaceSettings workspaceSettings, UserProjectSettings projectSettings, GlobalSettingsFile globalSettings, ConfigFile projectConfig, string projectIdentifier)
		{
			return ReadSyncFilterLines(workspaceSettings, projectSettings, globalSettings, projectConfig, projectIdentifier).Select(x => x.Line).ToArray();
		}

		/// <summary>
		/// The combined sync filter's lines with the setting each comes from, as <see cref="GlobalSettingsFile.SaveSyncFilterFile"/> writes them
		/// </summary>
		public static List<SyncFilterLine> ReadSyncFilterLines(UserWorkspaceSettings workspaceSettings, UserProjectSettings projectSettings, GlobalSettingsFile globalSettings, ConfigFile projectConfig, string projectIdentifier)
		{
			Dictionary<Guid, WorkspaceSyncCategory> syncCategories = ConfigUtils.GetSyncCategories(projectConfig);

			// check if any category is from the role
			IDictionary<string, Preset> roles = ConfigUtils.GetPresets(projectConfig, projectIdentifier);
			if (roles.TryGetValue(projectSettings.Preset, out Preset? role))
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
			return GlobalSettingsFile.GetCombinedSyncFilterLines(syncCategories, projectSettings.Preset, roles, globalSettings.Global.Filter, workspaceSettings.Filter, perforceSection);
		}

		/// <summary>
		/// What a sync of the workspace covers
		/// </summary>
		/// <param name="project">Project in the workspace</param>
		/// <param name="workspaceSettings">The workspace's settings</param>
		/// <param name="projectSettings">The user's settings for the project</param>
		/// <param name="globalSettings">The user's global settings</param>
		/// <param name="projectConfig">The project's configuration</param>
		/// <param name="binaries">Whether syncs get precompiled binaries (their zipped binaries filter applies)</param>
		public static WorkspaceSyncInputs Create(ProjectInfo project, UserWorkspaceSettings workspaceSettings, UserProjectSettings projectSettings, GlobalSettingsFile globalSettings, ConfigFile projectConfig, bool binaries)
		{
			List<string> syncFilter = ReadSyncFilter(workspaceSettings, projectSettings, globalSettings, projectConfig, project.ProjectIdentifier).ToList();
			if (binaries && ConfigUtils.TryGetProjectSetting(projectConfig, project.ProjectIdentifier, "ZippedBinariesSyncFilter", out string? zippedBinariesSyncFilter))
			{
				syncFilter.AddRange(zippedBinariesSyncFilter.Split('\n').Select(x => x.Trim()).Where(x => x.Length > 0));
			}

			WorkspaceUpdateOptions options = WorkspaceUpdateOptions.Sync | WorkspaceUpdateContext.GetOptionsFromConfig(globalSettings.Global, workspaceSettings);
			ISet<string> baseContentPaths = new HashSet<string>();
			if (project.IsUEFNProject && workspaceSettings.SyncBaseContent)
			{
				options |= WorkspaceUpdateOptions.SyncBaseContent;
				baseContentPaths = ConfigUtils.GetBaseContentPaths(projectConfig, project.ProjectIdentifier);
			}
			List<string> relativeSyncPaths = WorkspaceUpdate.GetRelativeSyncPaths(project, options, syncFilter, ConfigUtils.GetAdditionalPathsToSync(projectConfig), baseContentPaths);
			return new WorkspaceSyncInputs(syncFilter, options, relativeSyncPaths);
		}
	}
}
