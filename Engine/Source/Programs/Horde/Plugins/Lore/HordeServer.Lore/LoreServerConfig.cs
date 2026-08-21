// Copyright Epic Games, Inc. All Rights Reserved.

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
		public string ApiKey { get; set; } = String.Empty;
	}
}
