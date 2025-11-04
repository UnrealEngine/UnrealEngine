// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

using UnrealGameSync;
using UnrealGameSyncCmd.Utils;

namespace UnrealGameSyncCmd
{
	internal class CommandContext : IDisposable
	{
		public CommandLineArguments? Arguments { get; private set; }
		
		public ILogger? Logger { get; private set; }

		public ILoggerFactory? LoggerFactory { get; private set; }

		public UserSettings? GlobalSettings { get; private set; }

		public GlobalSettingsFile? UserSettings { get; private set; }

		public IHordeClient? HordeClient { get; private set; }

		public ICloudStorage? CloudStorage { get; private set; }

		public UserWorkspaceSettings? UserWorkspaceSettings { get; private set; }

		public UserProjectSettings? UserProjectSettings { get; private set; }

		public IPerforceConnection? PerforceClient { get; private set; }

		public WorkspaceStateWrapper? WorkspaceState { get; private set; }

		public ProjectInfo? ProjectInfo { get; private set; }

		public ConfigFile? ProjectConfig { get; private set; }

		private CommandContext()
		{
		}

		public void Dispose()
		{
			PerforceClient?.Dispose();
		}

		public static async Task<CommandContext> CreateAsync(
			CommandLineArguments arguments,
			ILogger logger,
			ILoggerFactory loggerFactory,
			GlobalSettingsFile userSettings,
			UserSettings? globalSettings,
			IHordeClient? hordeClient,
			ICloudStorage? cloudStorage)
		{
			CommandContext context = new CommandContext();
			context.Arguments = arguments;
			context.Logger = logger;
			context.LoggerFactory = loggerFactory;
			context.GlobalSettings = globalSettings;
			context.UserSettings = userSettings;
			context.HordeClient = hordeClient;
			context.CloudStorage = cloudStorage;
			context.UserWorkspaceSettings = UserSettingsUtils.ReadRequiredUserWorkspaceSettings();
			context.PerforceClient = await PerforceConnectionUtils.ConnectAsync(context.UserWorkspaceSettings, context.LoggerFactory!);
			context.WorkspaceState = await WorkspaceStateUtils.ReadWorkspaceState(context.PerforceClient, context.UserWorkspaceSettings, context.UserSettings!, context.Logger!);
			context.ProjectInfo = new ProjectInfo(context.UserWorkspaceSettings.RootDir, context.WorkspaceState.Current);
			context.ProjectConfig = await ConfigUtils.ReadProjectConfigFileAsync(context.PerforceClient, context.ProjectInfo, context.Logger, CancellationToken.None);
			context.UserProjectSettings = context.UserSettings!.FindOrAddProjectSettings(context.ProjectInfo, context.UserWorkspaceSettings, context.Logger);

			if (String.IsNullOrWhiteSpace(context.UserProjectSettings.Version))
			{
				context.UserProjectSettings.Preset = context.UserWorkspaceSettings.Preset;
				context.UserProjectSettings.Save(logger);
			}

			string? newPreset = null;
			// update the default preset
			if (ConfigUtils.GetDefaultPreset(context.ProjectConfig, context.ProjectInfo!.ProjectIdentifier, out string preset))
			{
				newPreset = preset;
			}

			// verify that the selected preset exists
			else if (!ConfigUtils.IsPresetAvailable(context.ProjectConfig, context.ProjectInfo!.ProjectIdentifier, context.UserProjectSettings.Preset))
			{
				newPreset = String.Empty;
			}

			if (newPreset != null)
			{
				context.UserWorkspaceSettings.Preset = newPreset;
				context.UserProjectSettings.Preset = newPreset;
				context.UserProjectSettings.Save(logger);
			}

			return context;
		}
	}
}
