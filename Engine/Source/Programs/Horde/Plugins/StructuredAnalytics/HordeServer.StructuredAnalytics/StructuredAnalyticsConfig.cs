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
		/// HTTPS endpoint for the OAuth2 client-credentials token exchange.
		/// When empty, no token is fetched and the connection string is used as-is.
		/// </summary>
		public string OAuthTokenEndpoint { get; set; } = String.Empty;

		/// <summary>
		/// OAuth2 scope sent in the token request. Defaults to <c>all-apis</c> (Databricks). Set to empty to omit the scope form field.
		/// </summary>
		public string OAuthScope { get; set; } = "all-apis";

		/// <summary>
		/// Connection-string key the access token is folded into. Defaults to
		/// <c>Auth_AccessToken</c> (Simba Spark ODBC driver convention).
		/// </summary>
		public string OAuthAccessTokenFragmentKey { get; set; } = "Auth_AccessToken";

		/// <summary>
		/// Secret-store ID for the OAuth client_id / client_secret pair.
		/// </summary>
		public string OAuthCredentialsSecretId { get; set; } = "";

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
