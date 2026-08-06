// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	interface IToolLaunchSettingsService
	{
		IReadOnlyList<string> GetAdditionalArguments(ToolId toolId);
		void SetAdditionalArguments(ToolId toolId, IReadOnlyList<string> arguments);
	}

	class ToolLaunchSettings
	{
		public Dictionary<string, List<string>> AdditionalArguments { get; set; } = new Dictionary<string, List<string>>();
	}

	class ToolLaunchSettingsService : IToolLaunchSettingsService
	{
		readonly JsonConfig<ToolLaunchSettings> _config;
		readonly object _lockObject = new object();

		public ToolLaunchSettingsService()
			: this(FileReference.Combine(Program.DataDir, "ToolLaunchSettings.json"))
		{
		}

		internal ToolLaunchSettingsService(FileReference file)
		{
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
					AdditionalArguments = new Dictionary<string, List<string>>(settings.AdditionalArguments)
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

		ToolLaunchSettings LoadSettings(bool throwOnError = false)
		{
			_config.LoadSettings(throwOnError);
			ToolLaunchSettings settings = _config.Current ?? new ToolLaunchSettings();
			settings.AdditionalArguments ??= new Dictionary<string, List<string>>();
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
	}
}
