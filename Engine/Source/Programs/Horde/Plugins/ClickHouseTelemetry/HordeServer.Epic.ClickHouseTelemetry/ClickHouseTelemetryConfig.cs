// Copyright Epic Games, Inc. All Rights Reserved.

using HordeServer.Plugins;

namespace HordeServer
{
	/// <summary>
	/// Configuration for the ClickHouseTelemetry plugin
	/// </summary>
	public class ClickHouseTelemetryConfig : IPluginConfig
	{
		/// <summary>
		/// Connection string for the ClickHouse database.
		/// Example: "Host=localhost;Port=8123;Database=horde_telemetry"
		/// </summary>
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
		/// Database name to use for telemetry tables.
		/// </summary>
		public string DefaultDatabaseName { get; set; } = "horde_telemetry";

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
		public bool EnableUnstructuredPath { get; set; } = true;

		/// <inheritdoc/>
		public void PostLoad(PluginConfigOptions configOptions)
		{
		}
	}
}
