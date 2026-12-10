// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using HordeServer.Plugins;

namespace HordeServer
{
	/// <summary>
	/// Runtime configuration for the Lore plugin, hot-reloaded from globals.json.
	/// The API key is deliberately not here: it is boot-time config on <see cref="LoreServerConfig"/>.
	/// </summary>
	public class LoreConfig : IPluginConfig
	{
		/// <summary>
		/// Address of the Lore server (e.g., "https://lore.example.com")
		/// </summary>
		public string Address { get; set; } = String.Empty;

		/// <summary>
		/// User agent string sent with Lore requests. The Lore server classifies traffic by
		/// user-agent pattern for telemetry, so this identifies Horde rather than the Lore CLI.
		/// </summary>
		public string UserAgent { get; set; } = s_defaultUserAgent;

		// Read from the ENTRY assembly (the server), not this plugin assembly: nothing stamps a
		// version onto HordeServer.Lore.dll, so its AssemblyVersion is always 1.0.0.0 and would make
		// the version component useless for telemetry. Computed once - a property initializer would
		// re-run reflection for every config instance deserialized from globals.json.
		static readonly string s_defaultUserAgent = CreateDefaultUserAgent();

		static string CreateDefaultUserAgent()
		{
			string? version = Assembly.GetEntryAssembly()?.GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion;
			return $"horde-server/{(String.IsNullOrEmpty(version) ? "unknown" : version)}";
		}

		/// <summary>
		/// Enable gRPC connection pooling for improved performance.
		/// When enabled, connections are reused from a pool instead of creating new ones.
		/// </summary>
		public bool EnableConnectionPooling { get; set; } = true;

		/// <summary>
		/// Maximum number of pooled gRPC connections.
		/// Only used when EnableConnectionPooling is true.
		/// </summary>
		public int ConnectionPoolMaxSize { get; set; } = 10;

		/// <summary>
		/// Connection lifetime in minutes before requiring refresh.
		/// Connections older than this are disposed and replaced.
		/// </summary>
		public int ConnectionLifetimeMinutes { get; set; } = 60;

		/// <summary>
		/// Enable branch resolution for preflight commits.
		/// When enabled, the server attempts to resolve which branch a preflight commit belongs to.
		/// </summary>
		public bool EnablePreflightBranchResolution { get; set; } = true;

		/// <summary>
		/// Maximum number of cached user entries.
		/// </summary>
		public int UserCacheSizeLimit { get; set; } = 2000;

		/// <summary>
		/// Enable user lookup caching.
		/// When enabled, user information is cached to reduce database lookups.
		/// </summary>
		public bool EnableUserCaching { get; set; } = true;

		/// <summary>
		/// Skip SSL certificate validation for Lore gRPC connections.
		/// WARNING: Only enable for development/testing with self-signed certificates.
		/// </summary>
		public bool SkipSslValidation { get; set; } = false;

		/// <summary>
		/// How long a resolved (branch, revision number) to revision signature mapping may be reused,
		/// in seconds. Zero disables the mapping cache.
		/// </summary>
		/// <remarks>
		/// Deliberately short. Unlike a signature, which is content-addressed and immutable, a
		/// (branch, number) pair is not stable: a force-push rewrites which commit a number refers to.
		/// This cache exists to collapse the duplicate lookups within one burst - a dashboard page
		/// that resolves the same bound several times, or a legacy numeric commit name read
		/// repeatedly - not to serve as a durable index. Raising it trades correctness under
		/// force-push for fewer round trips.
		/// </remarks>
		public int RevisionNumberCacheSeconds { get; set; } = 30;

		/// <inheritdoc/>
		public void PostLoad(PluginConfigOptions configOptions)
		{
		}
	}
}
