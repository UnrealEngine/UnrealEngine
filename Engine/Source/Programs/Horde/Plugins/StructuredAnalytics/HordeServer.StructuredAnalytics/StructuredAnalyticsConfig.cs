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

		/// <summary>
		/// Whether to disable stream-based authorization for analytics endpoints.
		/// When true, all authenticated users can access analytics data without stream-level ACL checks.
		/// </summary>
		public bool DisableStreamBasedAuth { get; set; } = false;

		/// <summary>
		/// Whether to allow non-admin users to access the endpoints that don't have stream guards.
		/// When false (default), only users with admin claims can access analytics data.
		/// When true, all authenticated users can access analytics telemetry data.
		/// </summary>
		public bool AllowNonAdminQueryAccess { get; set; } = false;

		/// <inheritdoc/>
		public void PostLoad(PluginConfigOptions configOptions)
		{
		}
	}
}
