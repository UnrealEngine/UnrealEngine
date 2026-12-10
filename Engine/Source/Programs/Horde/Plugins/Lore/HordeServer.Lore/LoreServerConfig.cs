// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using HordeServer.Configuration;
using HordeServer.Plugins;

namespace HordeServer
{
	/// <summary>
	/// Boot-time server configuration for the Lore plugin.
	/// Whether the service runs at all is the inherited <see cref="PluginServerConfig.Enabled"/>,
	/// so no globals.json edit can turn it on or off.
	/// </summary>
	public class LoreServerConfig : PluginServerConfig
	{
		/// <summary>
		/// API key for authenticating with the Lore server.
		/// Bound from environment/secrets rather than globals.json: globals.json is a Perforce
		/// file, and this key is forwarded to every agent that runs a Lore job.
		/// </summary>
		[Sensitive]
		public string ApiKey { get; set; } = String.Empty;

		/// <summary>
		/// Whether to mirror Lore commit metadata to the database and serve reads from it.
		/// </summary>
		/// <remarks>
		/// Boot-time rather than runtime because it selects which implementation is registered as the
		/// VCS service: exactly one may claim the name, so it cannot be switched after startup.
		/// Mirrors the Build plugin's <c>Commits.ReplicateMetadata</c>, and defaults to on for the
		/// same reason - without it every commit range read costs one RevisionInfo call per commit,
		/// because v1's ThinClientService has no batch form of that call. Lore can batch by other
		/// routes, none of them a drop-in; see the remarks on <c>LoreServiceCache</c> before
		/// concluding this mirror is the only option.
		/// </remarks>
		public bool ReplicateCommitMetadata { get; set; } = true;
	}
}
