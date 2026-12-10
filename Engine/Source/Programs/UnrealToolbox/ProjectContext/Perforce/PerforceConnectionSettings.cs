// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Perforce;
using System.Text.Json.Serialization;

namespace UnrealToolbox
{
	sealed record class PerforceConnectionEntry
	{
		public string ServerAndPort { get; init; } = String.Empty;
		public string UserName { get; init; } = String.Empty;
		[JsonIgnore]
		public string DisplayName => $"{ServerAndPort} ({UserName})";

		public string? Validate()
		{
			if (String.IsNullOrWhiteSpace(ServerAndPort) || ServerAndPort.Any(character => Char.IsWhiteSpace(character) || Char.IsControl(character))
				|| ServerAndPort.StartsWith("rsh:", StringComparison.OrdinalIgnoreCase)
				|| ServerAndPort.StartsWith('-'))
			{
				return "Enter a Perforce network server, for example ssl:server:1666.";
			}
			if (String.IsNullOrWhiteSpace(UserName) || UserName.Any(character => Char.IsWhiteSpace(character) || Char.IsControl(character)) || UserName.StartsWith('-'))
			{
				return "Enter a Perforce username without spaces.";
			}
			return null;
		}
	}

	class PerforceConnectionSettings
	{
		public bool UseDefaultConnection { get; init; } = true;
		public List<PerforceConnectionEntry> Connections { get; init; } = new List<PerforceConnectionEntry>();

		public IReadOnlyList<PerforceConnectionEntry> GetConnections(IPerforceSettings defaults)
		{
			IEnumerable<PerforceConnectionEntry> connections = Connections ?? new List<PerforceConnectionEntry>();
			if (UseDefaultConnection)
			{
				connections = connections.Prepend(new PerforceConnectionEntry { ServerAndPort = defaults.ServerAndPort, UserName = defaults.UserName });
			}
			return connections.Where(connection => connection != null)
				.Select(connection => connection with { ServerAndPort = connection.ServerAndPort?.Trim() ?? String.Empty, UserName = connection.UserName?.Trim() ?? String.Empty })
				.DistinctBy(connection => (connection.ServerAndPort.ToUpperInvariant(), connection.UserName))
				.OrderBy(connection => connection.ServerAndPort, StringComparer.OrdinalIgnoreCase)
				.ThenBy(connection => connection.UserName, StringComparer.Ordinal)
				.ToArray();
		}
	}
}
