// Copyright Epic Games, Inc. All Rights Reserved.

using HordeServer.Analytics;
using HordeServer.LicenseePromotionCandidate.Analytics;
using HordeServer.Plugins;
using Microsoft.AspNetCore.Builder;
using Microsoft.Extensions.DependencyInjection;

namespace HordeServer
{
	/// <summary>
	/// Entry point for the StructuredAnalytics plugin
	/// </summary>
	[Plugin("StructuredAnalytics", EnabledByDefault = false, GlobalConfigType = typeof(StructuredAnalyticsConfig), ServerConfigType = typeof(StructuredAnalyticsServerConfig))]
	public class StructuredAnalyticsPlugin : IPluginStartup
	{
		/// <summary>
		/// Constructor
		/// </summary>
		public StructuredAnalyticsPlugin()
		{
		}

		/// <inheritdoc/>
		public void Configure(IApplicationBuilder app)
		{
		}

		/// <inheritdoc/>
		public void ConfigureServices(IServiceCollection serviceCollection)
		{
			serviceCollection.AddSingleton<AnalyticsService>();

			serviceCollection.AddSingleton<IAuthenticationProvider, DatabricksTokenProvider<StructuredAnalyticsConfig>>();

			serviceCollection.AddHttpClient();
		}
	}

	/// <summary>
	/// Helper methods for StructuredAnalytics plugin config
	/// </summary>
	public static class StructuredAnalyticsExtensions
	{
		/// <summary>
		/// Configures the StructuredAnalytics plugin
		/// </summary>
		public static void AddStructuredAnalyticsConfig(this IDictionary<PluginName, IPluginConfig> dictionary, StructuredAnalyticsConfig config)
			=> dictionary[new PluginName("StructuredAnalytics")] = config;

		/// <summary>
		/// Gets configuration for the StructuredAnalytics plugin
		/// </summary>
		public static StructuredAnalyticsConfig GetStructuredAnalyticsConfig(this IDictionary<PluginName, IPluginConfig> dictionary)
			=> (StructuredAnalyticsConfig)dictionary[new PluginName("StructuredAnalytics")];
	}
}
