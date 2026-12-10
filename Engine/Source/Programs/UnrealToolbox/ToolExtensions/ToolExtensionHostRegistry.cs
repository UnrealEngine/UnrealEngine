// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	/// <summary>
	/// User-facing metadata and setup information for an external Tool Extension host.
	/// </summary>
	record class ToolExtensionHostInfo
	{
		public string Host { get; init; } = String.Empty;
		public IReadOnlyList<string> Aliases { get; init; } = Array.Empty<string>();
		public string DisplayName { get; init; } = String.Empty;
		public string MissingStatusText { get; init; } = String.Empty;
		public string InstallActionText { get; init; } = String.Empty;
		public string? SetupUrl { get; init; }
		public ToolExtensionHostIconDeploySettings? Icon { get; init; }
		public ToolExtensionHostAdapterDeploySettings? Adapter { get; init; }

		public bool Matches(string host)
		{
			if (String.Equals(Host, host, StringComparison.OrdinalIgnoreCase))
			{
				return true;
			}
			return Aliases.Any(alias => String.Equals(alias, host, StringComparison.OrdinalIgnoreCase));
		}

		public ToolExtensionHostInfo Apply(ToolExtensionHostDeploySettings settings)
		{
			return this with
			{
				Aliases = settings.Aliases?.Where(alias => !String.IsNullOrWhiteSpace(alias)).ToArray() ?? Aliases,
				DisplayName = String.IsNullOrWhiteSpace(settings.DisplayName) ? DisplayName : settings.DisplayName,
				MissingStatusText = String.IsNullOrWhiteSpace(settings.MissingStatusText) ? MissingStatusText : settings.MissingStatusText,
				InstallActionText = String.IsNullOrWhiteSpace(settings.InstallActionText) ? InstallActionText : settings.InstallActionText,
				SetupUrl = String.IsNullOrWhiteSpace(settings.SetupUrl) ? SetupUrl : settings.SetupUrl,
				Icon = settings.Icon ?? Icon,
				Adapter = settings.Adapter ?? Adapter,
			};
		}

		public IReadOnlyList<string> GetHostNames()
		{
			List<string> hostNames = new List<string> { Host };
			hostNames.AddRange(Aliases);
			return hostNames;
		}
	}

	/// <summary>
	/// Resolves metadata for known external Tool Extension hosts.
	/// </summary>
	class ToolExtensionHostRegistry
	{
		readonly IReadOnlyList<ToolExtensionHostInfo> _hosts;

		public ToolExtensionHostRegistry(IReadOnlyList<ToolExtensionHostInfo> hosts)
		{
			_hosts = hosts;
		}

		public static ToolExtensionHostRegistry Create(ToolExtensionsDeploySettings? settings = null)
		{
			List<ToolExtensionHostInfo> hosts = new List<ToolExtensionHostInfo>();

			if (settings != null)
			{
				foreach (ToolExtensionHostDeploySettings hostSettings in settings.Hosts)
				{
					if (String.IsNullOrWhiteSpace(hostSettings.Host))
					{
						continue;
					}

					int existingIdx = hosts.FindIndex(x => String.Equals(x.Host, hostSettings.Host, StringComparison.OrdinalIgnoreCase));
					if (existingIdx < 0 && hosts.Any(x => x.Matches(hostSettings.Host)))
					{
						throw new InvalidOperationException($"Tool extension host '{hostSettings.Host}' conflicts with an existing host alias.");
					}
					if (existingIdx >= 0)
					{
						hosts[existingIdx] = hosts[existingIdx].Apply(hostSettings);
					}
					else
					{
						hosts.Add(new ToolExtensionHostInfo
						{
							Host = hostSettings.Host,
							Aliases = hostSettings.Aliases?.Where(alias => !String.IsNullOrWhiteSpace(alias)).ToArray() ?? Array.Empty<string>(),
							DisplayName = String.IsNullOrWhiteSpace(hostSettings.DisplayName) ? FormatHost(hostSettings.Host) : hostSettings.DisplayName,
							MissingStatusText = hostSettings.MissingStatusText ?? String.Empty,
							InstallActionText = hostSettings.InstallActionText ?? String.Empty,
							SetupUrl = String.IsNullOrWhiteSpace(hostSettings.SetupUrl) ? null : hostSettings.SetupUrl,
							Icon = hostSettings.Icon,
							Adapter = hostSettings.Adapter,
						});
					}
					ValidateUniqueHostNames(hosts);
				}
			}

			return new ToolExtensionHostRegistry(hosts);
		}

		public ToolExtensionHostInfo? Find(string host)
			=> _hosts.FirstOrDefault(x => x.Matches(host));

		public IReadOnlyList<ToolExtensionHostInfo> Hosts => _hosts;

		static string FormatHost(string host)
		{
			if (String.IsNullOrWhiteSpace(host))
			{
				return "Unknown";
			}
			return Char.ToUpperInvariant(host[0]) + host.Substring(1);
		}

		static void ValidateUniqueHostNames(IEnumerable<ToolExtensionHostInfo> hosts)
		{
			Dictionary<string, string> seenNames = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			foreach (ToolExtensionHostInfo hostInfo in hosts)
			{
				foreach (string name in hostInfo.GetHostNames().Where(x => !String.IsNullOrWhiteSpace(x)))
				{
					if (seenNames.TryGetValue(name, out string? existingHost))
					{
						throw new InvalidOperationException($"Tool extension host name or alias '{name}' is already used by '{existingHost}'.");
					}
					seenNames[name] = hostInfo.Host;
				}
			}
		}
	}
}
