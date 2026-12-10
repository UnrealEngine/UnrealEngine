// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Data.Common;
using HordeServer.Analytics;
using HordeServer.Configuration;
using HordeServer.Plugins;

namespace HordeServer
{
	/// <summary>
	/// Configuration for the ClickHouseTelemetry plugin. Implements
	/// <see cref="IOAuthClientCredentialsConfig"/> so the sink can optionally
	/// participate in the shared OAuth2 token-exchange machinery for backends
	/// that front ClickHouse with bearer-token auth (e.g. ClickHouse Cloud
	/// behind an API gateway, or a future managed offering with OIDC).
	/// Empty <c>OAuthTokenEndpoint</c> = inert; the connection string is
	/// used verbatim with whatever auth (UID/PWD or none) it carries.
	/// </summary>
	public class ClickHouseTelemetryConfig : IPluginConfig, IOAuthClientCredentialsConfig
	{
		/// <summary>
		/// Connection string for the ClickHouse database.
		/// Example: "Host=localhost;Port=8123;Database=horde_telemetry"
		/// </summary>
		[Sensitive]
		public string ConnectionString { get; set; } = String.Empty;

		/// <summary>
		/// Allow list of event names to process. If empty, all events are processed.
		/// Events not in this list will be ignored.
		/// </summary>
		public List<string> AllowList { get; set; } = new List<string>();

		/// <summary>
		/// Whether to automatically create tables for telemetry record types.
		/// When enabled, tables are created based on AbstractTelemetryRecord attributes.
		/// </summary>
		public bool AutoCreateTables { get; set; } = true;

		/// <summary>
		/// Upper bound on events buffered in memory while ClickHouse is unreachable or inserts are
		/// failing. Beyond the bound the oldest events are dropped; drops are counted and reported in
		/// the server log.
		/// </summary>
		public int MaxQueueSize { get; set; } = 100_000;

		/// <summary>
		/// Database name to use for telemetry tables when neither the connection string nor the
		/// event's schema names one. See <see cref="ResolveDatabaseName"/> for the full precedence.
		/// </summary>
		public string DefaultDatabaseName { get; set; } = "horde_telemetry";

		/// <summary>
		/// Memoized <see cref="ParseConnectionStringDatabase"/> result, paired with the
		/// <see cref="ConnectionString"/> it came from. The pairing is what makes the memo
		/// self-invalidating, and it has to: a config built in code never runs <see cref="PostLoad"/>, so
		/// a memo holding only the result would serve a stale database for the object's lifetime.
		/// </summary>
		volatile ConnectionStringDatabaseMemo? _connectionStringDatabaseMemo;

		/// <summary>
		/// Database named by the <c>Database</c> key in <see cref="ConnectionString"/>, or null when it
		/// names none. Memoized so the ingest path does not re-parse per event. Internal because it
		/// describes the connection rather than configuring it; the only consumer is the sink.
		/// </summary>
		internal string? ConnectionStringDatabase
		{
			get
			{
				string connectionString = ConnectionString;

				ConnectionStringDatabaseMemo? memo = _connectionStringDatabaseMemo;
				if (memo == null || !String.Equals(memo.ConnectionString, connectionString, StringComparison.Ordinal))
				{
					// Re-parsing is idempotent, so a race here costs a redundant parse. Publishing the memo
					// as one object keeps a database from being seen against a string it didn't come from.
					memo = new ConnectionStringDatabaseMemo(connectionString, ParseConnectionStringDatabase(connectionString));
					_connectionStringDatabaseMemo = memo;
				}
				return memo.Database;
			}
		}

		/// <summary>
		/// Resolves the database a table lives in. Precedence, highest first:
		/// <list type="number">
		/// <item><description><see cref="ConnectionStringDatabase"/> — wins outright. ClickHouse deployments
		/// commonly scope credentials to a single database, so a database the server is explicitly
		/// connected to overrides anything a schema asks for.</description></item>
		/// <item><description><paramref name="schemaName"/>, the database the event's schema asks for.</description></item>
		/// <item><description><see cref="DefaultDatabaseName"/>.</description></item>
		/// </list>
		/// </summary>
		/// <param name="schemaName">Database requested by the schema, or null/empty when it names none.</param>
		public string ResolveDatabaseName(string? schemaName)
		{
			string? connectionDatabase = ConnectionStringDatabase;
			if (!String.IsNullOrEmpty(connectionDatabase))
			{
				return connectionDatabase;
			}
			return String.IsNullOrEmpty(schemaName) ? DefaultDatabaseName : schemaName;
		}

		/// <summary>
		/// Extracts the <c>Database</c> key from a connection string, or null when it is absent or empty.
		/// Parses via <see cref="DbConnectionStringBuilder"/> rather than searching the raw text so quoted
		/// and escaped values are read the way the driver reads them, and looks the key up directly rather
		/// than through <c>ClickHouseConnectionStringBuilder.Database</c> so an absent key stays
		/// distinguishable from the driver's implicit <c>default</c>.
		/// </summary>
		static string? ParseConnectionStringDatabase(string connectionString)
		{
			if (String.IsNullOrEmpty(connectionString))
			{
				return null;
			}

			try
			{
				// Keys on DbConnectionStringBuilder are case-insensitive, so "database=" matches too
				DbConnectionStringBuilder builder = new DbConnectionStringBuilder { ConnectionString = connectionString };
				if (builder.TryGetValue("Database", out object? value))
				{
					string? database = value?.ToString();
					return String.IsNullOrEmpty(database) ? null : database;
				}
			}
			catch (ArgumentException)
			{
				// Malformed connection string; opening the connection reports it properly
			}

			return null;
		}

		/// <summary>
		/// Batch size for bulk inserts.
		/// </summary>
		public int BatchSize { get; set; } = 1000;

		/// <summary>
		/// Flush interval in seconds. Events are batched and flushed at this interval.
		/// </summary>
		public int FlushIntervalSeconds { get; set; } = 30;

		/// <summary>
		/// Whether to enable the unstructured telemetry path.
		/// When true, events with [TelemetryEventAttribute] but without [AnalyticsTableGen]
		/// are stored in a raw staging table for future schematization.
		/// When false, such events are dropped.
		/// </summary>
		public bool EnableUnstructuredPath { get; set; } = false;

		/// <summary>
		/// When true, property names from incoming events and schema PropertyNames are both
		/// normalised (lowercased, '.', '_' and '-' stripped) before being matched against
		/// each other. This lets a column named <c>JobId</c> pick up an incoming property
		/// called <c>job_id</c>, <c>job-id</c>, <c>job.id</c>, or any casing variant — useful
		/// when ingest sources don't agree on naming conventions and rewriting the producer
		/// isn't an option. Off by default: matching stays case-insensitive but otherwise
		/// exact, preserving the original behaviour.
		/// </summary>
		public bool NormalizePropertiesOnIngest { get; set; } = false;

		/// <summary>
		/// HTTPS endpoint for the OAuth2 client-credentials token exchange. When
		/// empty (default), no bearer token is fetched and the ClickHouse
		/// connection string passes through verbatim — same wire behaviour as
		/// before this field existed.
		/// </summary>
		public string OAuthTokenEndpoint { get; set; } = String.Empty;

		/// <summary>
		/// OAuth2 scope sent in the token request. Defaults to <c>all-apis</c>
		/// matching the StructuredAnalytics convention. Set to empty to omit.
		/// </summary>
		public string OAuthScope { get; set; } = "all-apis";

		/// <summary>
		/// Connection-string key the access token would be folded into for ODBC
		/// backends. Unused for the ClickHouse native HTTP path (which uses
		/// Authorization: Bearer headers instead) but kept on the config for
		/// interface symmetry with the rest of the analytics OAuth surface.
		/// </summary>
		public string OAuthAccessTokenFragmentKey { get; set; } = "Auth_AccessToken";

		/// <summary>
		/// Secret-store ID for the OAuth client_id / client_secret pair.
		/// </summary>
		public string OAuthCredentialsSecretId { get; set; } = String.Empty;

		/// <inheritdoc/>
		public void PostLoad(PluginConfigOptions configOptions)
		{
			// Prime the memo so the first telemetry event after a config load doesn't pay for the parse
			_connectionStringDatabaseMemo = new ConnectionStringDatabaseMemo(ConnectionString, ParseConnectionStringDatabase(ConnectionString));
		}

		/// <summary>A parsed connection-string database, paired with the string it was parsed from.</summary>
		sealed record class ConnectionStringDatabaseMemo(string ConnectionString, string? Database);
	}
}
