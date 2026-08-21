// Copyright Epic Games, Inc. All Rights Reserved.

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
		/// <summary>
		/// Constructor
		/// </summary>
		public LorePlugin()
		{
		}

		/// <inheritdoc/>
		public void Configure(IApplicationBuilder app)
		{
		}

		/// <inheritdoc/>
		public void ConfigureServices(IServiceCollection serviceCollection)
		{
			serviceCollection.AddSingleton<LoreService>();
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
