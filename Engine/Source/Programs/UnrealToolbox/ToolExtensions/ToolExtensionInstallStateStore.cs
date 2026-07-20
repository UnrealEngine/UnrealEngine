// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;

namespace UnrealToolbox
{
	interface IToolExtensionInstallStateStore
	{
		ToolExtensionInstallRecord? GetRecord(ToolExtensionInfo extension);

		void SetRecord(ToolExtensionInfo extension, ToolExtensionInstallRecord record);

		void RemoveRecord(ToolExtensionInfo extension);
	}

	class ToolExtensionInstallRecord
	{
		public string? Version { get; set; }

		public string? SourceHash { get; set; }

		public DateTimeOffset InstalledAtUtc { get; set; }
	}

	class ToolExtensionInstallSettings
	{
		public Dictionary<string, ToolExtensionInstallRecord> Extensions { get; set; } = new Dictionary<string, ToolExtensionInstallRecord>(StringComparer.OrdinalIgnoreCase);
	}

	class JsonToolExtensionInstallStateStore : IToolExtensionInstallStateStore
	{
		readonly JsonConfig<ToolExtensionInstallSettings> _config;
		readonly object _lockObject = new object();

		public JsonToolExtensionInstallStateStore(FileReference file)
		{
			_config = new JsonConfig<ToolExtensionInstallSettings>(file);
			_config.LoadSettings();
		}

		public ToolExtensionInstallRecord? GetRecord(ToolExtensionInfo extension)
		{
			lock (_lockObject)
			{
				_config.LoadSettings();
				_config.Current.Extensions.TryGetValue(CreateKey(extension), out ToolExtensionInstallRecord? record);
				return record;
			}
		}

		public void SetRecord(ToolExtensionInfo extension, ToolExtensionInstallRecord record)
		{
			lock (_lockObject)
			{
				_config.LoadSettings();
				_config.Current.Extensions[CreateKey(extension)] = record;
				_config.UpdateSettings(_config.Current);
			}
		}

		public void RemoveRecord(ToolExtensionInfo extension)
		{
			lock (_lockObject)
			{
				_config.LoadSettings();
				if (_config.Current.Extensions.Remove(CreateKey(extension)))
				{
					_config.UpdateSettings(_config.Current);
				}
			}
		}

		static string CreateKey(ToolExtensionInfo extension)
			=> $"{Normalize(extension.Host)}|{Normalize(extension.Kind)}|{Normalize(extension.Id)}|{Normalize(extension.Profile)}";

		static string Normalize(string? value)
			=> String.IsNullOrWhiteSpace(value) ? String.Empty : value.Trim().ToUpperInvariant();
	}

	class NullToolExtensionInstallStateStore : IToolExtensionInstallStateStore
	{
		public static NullToolExtensionInstallStateStore Instance { get; } = new NullToolExtensionInstallStateStore();

		NullToolExtensionInstallStateStore()
		{ }

		public ToolExtensionInstallRecord? GetRecord(ToolExtensionInfo extension)
			=> null;

		public void SetRecord(ToolExtensionInfo extension, ToolExtensionInstallRecord record)
		{ }

		public void RemoveRecord(ToolExtensionInfo extension)
		{ }
	}
}
