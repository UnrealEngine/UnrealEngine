// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace UnrealToolbox
{
	interface IToolLaunchSettingsService
	{
		IReadOnlyList<string> GetAdditionalArguments(ToolId toolId);
		void SetAdditionalArguments(ToolId toolId, IReadOnlyList<string> arguments);
		ToolLaunchProfileSelection? GetSelectedProfile(ToolId toolId);
		void SetSelectedProfile(ToolId toolId, ToolLaunchProfileSelection selection);
	}

	class ToolLaunchSettings
	{
		public Dictionary<string, List<string>> AdditionalArguments { get; set; } = new Dictionary<string, List<string>>();
		public Dictionary<string, ToolLaunchProfileSelection> SelectedProfiles { get; set; } = new Dictionary<string, ToolLaunchProfileSelection>();
	}

	class ToolLaunchSettingsService : IToolLaunchSettingsService
	{
		readonly JsonConfig<ToolLaunchSettings> _config;
		readonly ILogger<ToolLaunchSettingsService> _logger;
		readonly object _lockObject = new object();

		public ToolLaunchSettingsService(ILogger<ToolLaunchSettingsService> logger)
			: this(FileReference.Combine(Program.DataDir, "ToolLaunchSettings.json"), logger)
		{
		}

		internal ToolLaunchSettingsService(FileReference file, ILogger<ToolLaunchSettingsService>? logger = null)
		{
			_logger = logger ?? NullLogger<ToolLaunchSettingsService>.Instance;
			_config = new JsonConfig<ToolLaunchSettings>(file);
			_config.LoadSettings();
		}

		public IReadOnlyList<string> GetAdditionalArguments(ToolId toolId)
		{
			lock (_lockObject)
			{
				ToolLaunchSettings settings = LoadSettings();
				return settings.AdditionalArguments.TryGetValue(toolId.ToString(), out List<string>? arguments)
					? arguments?.Where(argument => argument != null).ToArray() ?? Array.Empty<string>()
					: Array.Empty<string>();
			}
		}

		public void SetAdditionalArguments(ToolId toolId, IReadOnlyList<string> arguments)
		{
			lock (_lockObject)
			{
				ToolLaunchSettings settings = LoadSettings(throwOnError: true);
				ToolLaunchSettings updatedSettings = new ToolLaunchSettings
				{
					AdditionalArguments = new Dictionary<string, List<string>>(settings.AdditionalArguments),
					SelectedProfiles = new Dictionary<string, ToolLaunchProfileSelection>(settings.SelectedProfiles)
				};
				List<string> validArguments = arguments.Where(argument => argument != null).ToList();
				if (validArguments.Count == 0)
				{
					updatedSettings.AdditionalArguments.Remove(toolId.ToString());
				}
				else
				{
					updatedSettings.AdditionalArguments[toolId.ToString()] = validArguments;
				}
				_config.UpdateSettings(updatedSettings);
			}
		}

		public ToolLaunchProfileSelection? GetSelectedProfile(ToolId toolId)
		{
			lock (_lockObject)
			{
				try
				{
					ToolLaunchSettings settings = LoadSettings(throwOnError: true);
					return settings.SelectedProfiles.TryGetValue(toolId.ToString(), out ToolLaunchProfileSelection? selection)
						? selection ?? new ToolLaunchProfileSelection()
						: null;
				}
				catch (Exception exception) when (exception is not OperationCanceledException)
				{
					_logger.LogWarning(exception, "Unable to read launch profile selection for tool {ToolId}", toolId);
					// An unreadable preference must not authorize the implicit single-profile launch.
					return new ToolLaunchProfileSelection();
				}
			}
		}

		public void SetSelectedProfile(ToolId toolId, ToolLaunchProfileSelection selection)
		{
			ArgumentNullException.ThrowIfNull(selection);
			lock (_lockObject)
			{
				ToolLaunchSettings settings = LoadSettings(throwOnError: true);
				ToolLaunchSettings updatedSettings = new ToolLaunchSettings
				{
					AdditionalArguments = new Dictionary<string, List<string>>(settings.AdditionalArguments),
					SelectedProfiles = new Dictionary<string, ToolLaunchProfileSelection>(settings.SelectedProfiles)
				};
				updatedSettings.SelectedProfiles[toolId.ToString()] = selection;
				_config.UpdateSettings(updatedSettings);
			}
		}

		ToolLaunchSettings LoadSettings(bool throwOnError = false)
		{
			_config.LoadSettings(throwOnError);
			ToolLaunchSettings settings = _config.Current ?? new ToolLaunchSettings();
			settings.AdditionalArguments ??= new Dictionary<string, List<string>>();
			settings.SelectedProfiles ??= new Dictionary<string, ToolLaunchProfileSelection>();
			return settings;
		}
	}

	class NullToolLaunchSettingsService : IToolLaunchSettingsService
	{
		public static NullToolLaunchSettingsService Instance { get; } = new NullToolLaunchSettingsService();

		NullToolLaunchSettingsService()
		{
		}

		public IReadOnlyList<string> GetAdditionalArguments(ToolId toolId) => Array.Empty<string>();

		public void SetAdditionalArguments(ToolId toolId, IReadOnlyList<string> arguments)
		{
		}

		public ToolLaunchProfileSelection? GetSelectedProfile(ToolId toolId) => null;

		public void SetSelectedProfile(ToolId toolId, ToolLaunchProfileSelection selection)
		{
		}
	}
}
