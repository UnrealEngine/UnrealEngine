// Copyright Epic Games, Inc. All Rights Reserved.

namespace HordeServer.Analytics
{
	/// <summary>
	/// Connection configuration consumed by analytics services and the OAuth token
	/// provider. Backend-agnostic — fields are named for the protocol (OAuth2, ODBC),
	/// not for any specific data source. Deployments that need a token (e.g. Databricks via the Simba ODBC driver) populate the OAuth fields; deployments
	/// that authenticate via the connection string itself (e.g. ClickHouse local
	/// with UID/PWD) leave them empty and the provider silently no-ops.
	/// </summary>
	public interface IAnalyticsConnectionConfig
	{
		/// <summary>
		/// HTTPS endpoint for the OAuth2 client-credentials token exchange. When
		/// empty, the auth provider is inert: connection strings flow through
		/// untouched. Required only for token-authenticated backends.
		/// </summary>
		string OAuthTokenEndpoint { get; }

		/// <summary>
		/// OAuth2 scope passed in the client-credentials request (form field
		/// <c>scope</c>). Empty omits the field. Defaults to <c>all-apis</c>; other providers may need a URL-shaped scope or none at all.
		/// </summary>
		string OAuthScope { get; }

		/// <summary>
		/// Connection-string key the access token is folded into when building the
		/// final ODBC connection string. Defaults to <c>Auth_AccessToken</c> for the
		/// Simba Spark ODBC driver. Other drivers may use different keys (e.g.
		/// <c>AccessToken</c>, <c>JWT</c>).
		/// </summary>
		string OAuthAccessTokenFragmentKey { get; }

		/// <summary>
		/// Secret-store ID under which the OAuth client_id and client_secret are
		/// stored. Override per deployment if multiple OAuth providers coexist.
		/// </summary>
		string OAuthCredentialsSecretId { get; }

		/// <summary>
		/// Connection string for ODBC connector.
		/// </summary>
		/// <remarks>Not ';' terminated.</remarks>
		string ODBCConnectionString { get; }

		/// <summary>
		/// Connection string refresh time, in minutes.
		/// </summary>
		int? ODBCConnectionStringRefreshTimeMins { get; }
	}
}
