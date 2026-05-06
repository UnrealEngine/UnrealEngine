// Copyright Epic Games, Inc. All Rights Reserved.

namespace HordeServer.Analytics
{
	/// <summary>
	/// Subset of analytics config that drives the generic OAuth2 client-credentials token exchange. 
	/// Split out from <see cref="IAnalyticsConnectionConfig"/> so configs that don't need ODBC (e.g. write-side sinks like ClickHouseTelemetry using the native HTTP protocol) can participate in OAuth token retrieval without dragging in <c>ODBCConnectionString</c> fields they'd never populate.
	///
	/// Any class implementing this can be the <c>TConfig</c> of <see cref="OAuthClientCredentialsTokenProvider{TConfig}"/>. ODBC consumers continue to satisfy this via <see cref="IAnalyticsConnectionConfig"/> which inherits from here.
	/// </summary>
	public interface IOAuthClientCredentialsConfig
	{
		/// <summary>
		/// HTTPS endpoint for the OAuth2 client-credentials token exchange. When empty, the auth provider is inert: every call returns null, so connection strings (and HTTP requests) flow through untouched. Required only for token-authenticated backends.
		/// </summary>
		string OAuthTokenEndpoint { get; }

		/// <summary>
		/// OAuth2 scope passed in the client-credentials request (form field <c>scope</c>). Empty omits the field. Defaults to <c>all-apis</c> for Databricks; other providers may need a URL-shaped scope or none at all.
		/// </summary>
		string OAuthScope { get; }

		/// <summary>
		/// Connection-string key the access token is folded into when building the final ODBC connection string. Defaults to <c>Auth_AccessToken</c> for the Simba Spark ODBC driver. Other ODBC drivers may use different keys.
		/// 
		/// Irrelevant for HTTP-based backends that consume the token via the raw <see cref="IAuthenticationProvider{TConfig}.GetTokenAsync"/> path (e.g. as an Authorization: Bearer header).
		/// </summary>
		string OAuthAccessTokenFragmentKey { get; }

		/// <summary>
		/// Secret-store ID under which the OAuth client_id and client_secret are stored. Override per deployment if multiple OAuth providers coexist.
		/// </summary>
		string OAuthCredentialsSecretId { get; }
	}
}
