// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		string? GetTerminalWorkingDirectory(ToolId toolId, ToolLaunchProfile profile, IReadOnlyList<ToolLaunchProfile> profiles) => null;
		void SetTerminalWorkingDirectory(ToolId toolId, ToolLaunchProfile profile, IReadOnlyList<ToolLaunchProfile> profiles, string workingDirectory)
			=> throw new NotSupportedException("This settings provider does not support remembering terminal working directories.");
	}

	class ToolLaunchSettings
	{
		public Dictionary<string, List<string>> AdditionalArguments { get; set; } = new Dictionary<string, List<string>>();
		public Dictionary<string, ToolLaunchProfileSelection> SelectedProfiles { get; set; } = new Dictionary<string, ToolLaunchProfileSelection>();
		public Dictionary<string, List<TerminalWorkingDirectoryPreference>> TerminalWorkingDirectories { get; set; } = new Dictionary<string, List<TerminalWorkingDirectoryPreference>>();
	}

	sealed class TerminalWorkingDirectoryPreference
	{
		public ToolLaunchProfileSelection? Profile { get; set; }
		public string? WorkingDirectory { get; set; }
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
					SelectedProfiles = new Dictionary<string, ToolLaunchProfileSelection>(settings.SelectedProfiles),
					TerminalWorkingDirectories = new Dictionary<string, List<TerminalWorkingDirectoryPreference>>(settings.TerminalWorkingDirectories)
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
					SelectedProfiles = new Dictionary<string, ToolLaunchProfileSelection>(settings.SelectedProfiles),
					TerminalWorkingDirectories = new Dictionary<string, List<TerminalWorkingDirectoryPreference>>(settings.TerminalWorkingDirectories)
				};
				updatedSettings.SelectedProfiles[toolId.ToString()] = selection;
				_config.UpdateSettings(updatedSettings);
			}
		}

		public string? GetTerminalWorkingDirectory(ToolId toolId, ToolLaunchProfile profile, IReadOnlyList<ToolLaunchProfile> profiles)
		{
			lock (_lockObject)
			{
				ToolLaunchSettings settings = LoadSettings(throwOnError: true);
				if (!settings.TerminalWorkingDirectories.TryGetValue(toolId.ToString(), out List<TerminalWorkingDirectoryPreference>? preferences) || preferences == null)
				{
					return null;
				}
				TerminalWorkingDirectoryPreference[] matches = preferences.Where(preference => preference?.Profile?.Resolve(profiles)?.Id == profile.Id).ToArray();
				if (matches.Length == 0)
				{
					return null;
				}
				return matches.Length == 1 ? matches[0].WorkingDirectory ?? String.Empty : String.Empty;
			}
		}

		public void SetTerminalWorkingDirectory(ToolId toolId, ToolLaunchProfile profile, IReadOnlyList<ToolLaunchProfile> profiles, string workingDirectory)
		{
			if (String.IsNullOrEmpty(workingDirectory) || !Path.IsPathFullyQualified(workingDirectory))
			{
				throw new ArgumentException("The terminal working directory must be fully qualified.", nameof(workingDirectory));
			}
			string directory = Path.GetFullPath(workingDirectory);
			ToolLaunchProfileSelection selection = ToolLaunchProfileSelection.FromProfile(profile);
			if (selection.Resolve(profiles)?.Id != profile.Id)
			{
				throw new ArgumentException("The terminal launch profile must still be available.", nameof(profile));
			}
			lock (_lockObject)
			{
				ToolLaunchSettings settings = LoadSettings(throwOnError: true);
				ToolLaunchSettings updatedSettings = new ToolLaunchSettings
				{
					AdditionalArguments = new Dictionary<string, List<string>>(settings.AdditionalArguments),
					SelectedProfiles = new Dictionary<string, ToolLaunchProfileSelection>(settings.SelectedProfiles),
					TerminalWorkingDirectories = new Dictionary<string, List<TerminalWorkingDirectoryPreference>>(settings.TerminalWorkingDirectories)
				};
				settings.TerminalWorkingDirectories.TryGetValue(toolId.ToString(), out List<TerminalWorkingDirectoryPreference>? existing);
				List<TerminalWorkingDirectoryPreference> preferences = existing?.Where(preference => preference?.Profile?.Resolve(profiles)?.Id != profile.Id).ToList()
					?? new List<TerminalWorkingDirectoryPreference>();
				preferences.Add(new TerminalWorkingDirectoryPreference { Profile = selection, WorkingDirectory = directory });
				updatedSettings.TerminalWorkingDirectories[toolId.ToString()] = preferences;
				_config.UpdateSettings(updatedSettings);
			}
		}

		ToolLaunchSettings LoadSettings(bool throwOnError = false)
		{
			_config.LoadSettings(throwOnError);
			ToolLaunchSettings settings = _config.Current ?? new ToolLaunchSettings();
			settings.AdditionalArguments ??= new Dictionary<string, List<string>>();
			settings.SelectedProfiles ??= new Dictionary<string, ToolLaunchProfileSelection>();
			settings.TerminalWorkingDirectories ??= new Dictionary<string, List<TerminalWorkingDirectoryPreference>>();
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

		public string? GetTerminalWorkingDirectory(ToolId toolId, ToolLaunchProfile profile, IReadOnlyList<ToolLaunchProfile> profiles) => null;

		public void SetTerminalWorkingDirectory(ToolId toolId, ToolLaunchProfile profile, IReadOnlyList<ToolLaunchProfile> profiles, string workingDirectory)
		{
		}
	}
}
