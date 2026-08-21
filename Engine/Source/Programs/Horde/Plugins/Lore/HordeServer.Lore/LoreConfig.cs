// Copyright Epic Games, Inc. All Rights Reserved.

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
		/// User agent string sent with Lore requests
		/// </summary>
		public string UserAgent { get; set; } = "lore/0.4.3-nightly+0";

		/// <summary>
		/// Enable the RevisionList API for efficient number-to-hash resolution.
		/// Requires Lore server support for the RevisionList RPC method.
		/// When disabled, falls back to iterating from HEAD with client-side filtering.
		/// </summary>
		public bool UseRevisionListApi { get; set; } = false;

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
		/// Duration in minutes to cache branch lookups.
		/// </summary>
		public int BranchCacheDurationMinutes { get; set; } = 2;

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

		/// <inheritdoc/>
		public void PostLoad(PluginConfigOptions configOptions)
		{
		}
	}
}
