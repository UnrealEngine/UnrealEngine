// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using HordeServer.Jobs;
using HordeServer.Plugins;
using HordeServer.VersionControl;
using HordeServer.VersionControl.Lore;
using Microsoft.AspNetCore.Builder;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;

namespace HordeServer
{
	/// <summary>
	/// Entry point for the Lore plugin
	/// </summary>
	[Plugin("Lore", EnabledByDefault = false, DependsOn = ["Build"], GlobalConfigType = typeof(LoreConfig), ServerConfigType = typeof(LoreServerConfig))]
	public class LorePlugin : IPluginStartup
	{
		readonly LoreServerConfig _staticConfig;

		/// <summary>
		/// Constructor
		/// </summary>
		public LorePlugin(LoreServerConfig staticConfig)
		{
			_staticConfig = staticConfig;
		}

		/// <inheritdoc/>
		public void Configure(IApplicationBuilder app)
		{
		}

		/// <inheritdoc/>
		public void ConfigureServices(IServiceCollection serviceCollection)
		{
			// Register exactly ONE implementation as the VCS service. CommitService keys services by
			// their Name and throws from its CONSTRUCTOR on a duplicate, so registering both the
			// cached and uncached variants stops the server from starting at all.
			if (_staticConfig.ReplicateCommitMetadata)
			{
				serviceCollection.AddSingleton<LoreServiceCache>();
				serviceCollection.AddSingleton<LoreService>(sp => sp.GetRequiredService<LoreServiceCache>());
			}
			else
			{
				serviceCollection.AddSingleton<LoreService>();
			}

			serviceCollection.AddSingleton<IVersionControlService>(sp => sp.GetRequiredService<LoreService>());
			serviceCollection.AddSingleton<IHostedService>(sp => sp.GetRequiredService<LoreService>());

			// Lore workspace credential provider
			serviceCollection.AddSingleton<ILoreWorkspaceService, LoreWorkspaceService>();

			// Lore workspace enricher - injects Lore credentials into workspace messages
			serviceCollection.AddSingleton<IWorkspaceMessageEnricher, LoreWorkspaceEnricher>();
		}
	}

	/// <summary>
	/// Helper methods for Lore plugin config
	/// </summary>
	public static class LorePluginExtensions
	{
		/// <summary>
		/// Configures the Lore plugin
		/// </summary>
		public static void AddLoreConfig(this IDictionary<PluginName, IPluginConfig> dictionary, LoreConfig loreConfig)
			=> dictionary[new PluginName("Lore")] = loreConfig;

		/// <summary>
		/// Gets configuration for the Lore plugin
		/// </summary>
		public static LoreConfig GetLoreConfig(this IDictionary<PluginName, IPluginConfig> dictionary)
			=> (LoreConfig)dictionary[new PluginName("Lore")];
	}
}
