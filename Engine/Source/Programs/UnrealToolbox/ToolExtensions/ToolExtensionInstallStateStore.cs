// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealToolbox
{
	interface IToolExtensionInstallStateStore
	{
		ToolExtensionInstallRecord? GetRecord(ToolExtensionInfo extension);

		void SetRecord(ToolExtensionInfo extension, ToolExtensionInstallRecord record);

		void RemoveRecord(ToolExtensionInfo extension);

		IReadOnlyList<ToolExtensionInstallRecord> GetOtherSkillRecords(ToolExtensionInfo extension)
			=> Array.Empty<ToolExtensionInstallRecord>();
	}

	class ToolExtensionInstallRecord
	{
		public string? Version { get; set; }

		public string? SourceHash { get; set; }

		public DateTimeOffset InstalledAtUtc { get; set; }

		public string? PackageSourceUrl { get; set; }
		public string? PackageSourceRef { get; set; }
		public string? PackageCommit { get; set; }
		public string? SkillDirectory { get; set; }
		public string[]? SkillNames { get; set; }
		public Dictionary<string, string>? SkillFiles { get; set; }
	}

	class ToolExtensionInstallSettings
	{
		public Dictionary<string, ToolExtensionInstallRecord> Extensions { get; set; } = new Dictionary<string, ToolExtensionInstallRecord>(StringComparer.Ordinal);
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

		public IReadOnlyList<ToolExtensionInstallRecord> GetOtherSkillRecords(ToolExtensionInfo extension)
		{
			lock (_lockObject)
			{
				_config.LoadSettings();
				string key = CreateKey(extension);
				return _config.Current.Extensions.Where(pair => !String.Equals(pair.Key, key, StringComparison.Ordinal) && pair.Value.SkillDirectory != null)
					.Select(pair => pair.Value).ToArray();
			}
		}

		static string CreateKey(ToolExtensionInfo extension)
		{
			string key = $"{Normalize(extension.Host)}|{Normalize(extension.Kind)}|{Normalize(extension.Id)}|{Normalize(extension.Profile)}";
			if (String.Equals(extension.Kind, GhSkillToolExtensionOperations.Kind, StringComparison.OrdinalIgnoreCase))
			{
				string scope = Normalize(extension.Parameters.GetValueOrDefault("scope", "user"));
				string project = scope == "PROJECT" ? extension.Parameters.GetValueOrDefault("projectRoot", String.Empty) : String.Empty;
				if (Path.IsPathFullyQualified(project))
				{
					project = Path.TrimEndingDirectorySeparator(Path.GetFullPath(project));
				}
				key += $"|{scope}|{(OperatingSystem.IsWindows() ? project.ToUpperInvariant() : project)}|{Normalize(extension.SourceName)}";
			}
			return key;
		}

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
