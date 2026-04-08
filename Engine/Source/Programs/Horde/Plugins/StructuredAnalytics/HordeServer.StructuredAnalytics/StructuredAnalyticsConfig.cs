// Copyright Epic Games, Inc. All Rights Reserved.

using HordeServer.Analytics;
using HordeServer.Plugins;

namespace HordeServer
{
	/// <summary>
	/// Configuration for the StructuredAnalytics plugin
	/// </summary>
	public class StructuredAnalyticsConfig : IPluginConfig, IAnalyticsConnectionConfig
	{
		/// <summary>
		/// The Databricks token Api.
		/// </summary>
		public string DatabricksTokenApi { get; set; } = String.Empty;

		/// <summary>
		/// Connection string for ODBC connector.
		/// </summary>
		/// <remarks>Not ';' terminated.</remarks>
		public string ODBCConnectionString { get; set; } = String.Empty;

		/// <summary>
		/// Connection string refresh time, in minutes.
		/// </summary>
		public int? ODBCConnectionStringRefreshTimeMins { get; set; }

		/// <inheritdoc/>
		public void PostLoad(PluginConfigOptions configOptions)
		{
		}
	}
}
