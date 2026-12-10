// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel.DataAnnotations.Schema;
using EpicGames.Analytics;
using EpicGames.Analytics.Telemetry;

namespace HordeServer.Telemetry
{
	/// <summary>
	/// Hourly snapshot of database-wide statistics, emitted by MongoMaintenanceService diagnostics
	/// </summary>
	[AnalyticsTableGen]
	[Table("horde.db_stats")]
	[TelemetryEvent(DefaultEventName)]
	public record DatabaseStatsTelemetry : AbstractTelemetryRecord
	{
		/// <summary>
		/// Default telemetry event name
		/// </summary>
		public const string DefaultEventName = "Horde.DatabaseStats";

		/// <summary>
		/// Current schema version
		/// </summary>
		public const int CurrentSchemaVersion = 1;

		/// <summary>
		/// Number of collections in the database
		/// </summary>
		[Column("num_collections")]
		public long NumCollections { get; init; }

		/// <summary>
		/// Number of documents in the database
		/// </summary>
		[Column("num_documents")]
		public long NumDocuments { get; init; }

		/// <summary>
		/// Total size of uncompressed document data, in bytes
		/// </summary>
		[Column("data_size")]
		public double DataSize { get; init; }

		/// <summary>
		/// Total storage allocated to collections, in bytes
		/// </summary>
		[Column("storage_size")]
		public double StorageSize { get; init; }

		/// <summary>
		/// Number of indexes in the database
		/// </summary>
		[Column("num_indexes")]
		public long NumIndexes { get; init; }

		/// <summary>
		/// Total size of all indexes, in bytes
		/// </summary>
		[Column("index_size")]
		public double IndexSize { get; init; }

		/// <summary>
		/// Number of open connections
		/// </summary>
		[Column("connections")]
		public long Connections { get; init; }

		/// <summary>
		/// Insert operations per second, sampled over a short window
		/// </summary>
		[Column("insert_rate")]
		public double InsertRate { get; init; }

		/// <summary>
		/// Query operations per second, sampled over a short window
		/// </summary>
		[Column("query_rate")]
		public double QueryRate { get; init; }

		/// <summary>
		/// Update operations per second, sampled over a short window
		/// </summary>
		[Column("update_rate")]
		public double UpdateRate { get; init; }

		/// <summary>
		/// Delete operations per second, sampled over a short window
		/// </summary>
		[Column("delete_rate")]
		public double DeleteRate { get; init; }

		/// <summary>
		/// Commands per second, sampled over a short window
		/// </summary>
		[Column("command_rate")]
		public double CommandRate { get; init; }

		/// <summary>
		/// Number of collections whose declared indexes have not been fully applied
		/// </summary>
		[Column("pending_index_updates")]
		public long PendingIndexUpdates { get; init; }

		/// <summary>
		/// Constructor
		/// </summary>
		public DatabaseStatsTelemetry() : base(DefaultEventName, CurrentSchemaVersion)
		{
		}
	}

	/// <summary>
	/// Hourly per-collection statistics, emitted by MongoMaintenanceService diagnostics. Scan counters are
	/// reported by Amazon DocumentDB and read as zero on plain MongoDB.
	/// </summary>
	[AnalyticsTableGen]
	[Table("horde.db_collection_stats")]
	[TelemetryEvent(DefaultEventName)]
	public record DatabaseCollectionStatsTelemetry : AbstractTelemetryRecord
	{
		/// <summary>
		/// Default telemetry event name
		/// </summary>
		public const string DefaultEventName = "Horde.DatabaseCollectionStats";

		/// <summary>
		/// Current schema version
		/// </summary>
		public const int CurrentSchemaVersion = 1;

		/// <summary>
		/// Name of the collection
		/// </summary>
		[Column("collection")]
		public string Collection { get; init; } = String.Empty;

		/// <summary>
		/// Size of uncompressed document data, in bytes
		/// </summary>
		[Column("size")]
		public double Size { get; init; }

		/// <summary>
		/// Collection scans since the database server started
		/// </summary>
		[Column("coll_scans_total")]
		public long CollScansTotal { get; init; }

		/// <summary>
		/// Collection scans since the previous diagnostics pass
		/// </summary>
		[Column("coll_scans_delta")]
		public long CollScansDelta { get; init; }

		/// <summary>
		/// Constructor
		/// </summary>
		public DatabaseCollectionStatsTelemetry() : base(DefaultEventName, CurrentSchemaVersion)
		{
		}
	}

	/// <summary>
	/// Aggregated database operations per caller, collection and command over one operation telemetry
	/// interval, emitted by each instance from its MongoOperationTracker aggregates. This is the full-coverage
	/// view of who drives load where; individual outliers are reported separately as slow operations. When an
	/// instance exceeds its aggregate key limit, the excess is recorded against the user with a route of
	/// <see cref="OverflowLabel"/> and no collection or command, and past a second limit against a user of
	/// <see cref="OverflowLabel"/>.
	/// </summary>
	[AnalyticsTableGen]
	[Table("horde.db_operations")]
	[TelemetryEvent(DefaultEventName)]
	public record DatabaseOperationsTelemetry : AbstractTelemetryRecord
	{
		/// <summary>
		/// Default telemetry event name
		/// </summary>
		public const string DefaultEventName = "Horde.DatabaseOperations";

		/// <summary>
		/// Current schema version
		/// </summary>
		public const int CurrentSchemaVersion = 1;

		/// <summary>
		/// Placeholder recorded in place of the dimensions an overflow row drops: the route of a per-user
		/// overflow row, and the user of the unattributed one
		/// </summary>
		public const string OverflowLabel = "(overflow)";

		/// <summary>
		/// User or service account which issued the operations; "(server)" for background work,
		/// <see cref="OverflowLabel"/> for operations beyond the aggregate key limits
		/// </summary>
		[Column("user")]
		public string User { get; init; } = String.Empty;

		/// <summary>
		/// HTTP method of the originating route, when issued from a request
		/// </summary>
		[Column("method")]
		public string Method { get; init; } = String.Empty;

		/// <summary>
		/// Route template of the originating request (eg. /api/v1/jobs/{jobId})
		/// </summary>
		[Column("route")]
		public string Route { get; init; } = String.Empty;

		/// <summary>
		/// Target collection
		/// </summary>
		[Column("collection")]
		public string Collection { get; init; } = String.Empty;

		/// <summary>
		/// Command name (find, update, aggregate, ...)
		/// </summary>
		[Column("command")]
		public string Command { get; init; } = String.Empty;

		/// <summary>
		/// Number of operations in the interval
		/// </summary>
		[Column("op_count")]
		public long OpCount { get; init; }

		/// <summary>
		/// Sum of operation durations in the interval, in milliseconds
		/// </summary>
		[Column("total_duration_ms")]
		public double TotalDurationMs { get; init; }

		/// <summary>
		/// Longest single operation in the interval, in milliseconds
		/// </summary>
		[Column("max_duration_ms")]
		public double MaxDurationMs { get; init; }

		/// <summary>
		/// Length of the aggregation interval, in seconds
		/// </summary>
		[Column("interval_seconds")]
		public double IntervalSeconds { get; init; }

		/// <summary>
		/// Constructor
		/// </summary>
		public DatabaseOperationsTelemetry() : base(DefaultEventName, CurrentSchemaVersion)
		{
		}
	}

	/// <summary>
	/// A completed database operation which ranked among the slowest in the tracking window, emitted by
	/// MongoMaintenanceService diagnostics
	/// </summary>
	[AnalyticsTableGen]
	[Table("horde.db_slow_operations")]
	[TelemetryEvent(DefaultEventName)]
	public record DatabaseSlowOperationTelemetry : AbstractTelemetryRecord
	{
		/// <summary>
		/// Default telemetry event name
		/// </summary>
		public const string DefaultEventName = "Horde.DatabaseSlowOperation";

		/// <summary>
		/// Current schema version
		/// </summary>
		public const int CurrentSchemaVersion = 1;

		/// <summary>
		/// Time the operation completed
		/// </summary>
		[Column("completed_at")]
		public DateTime CompletedAt { get; init; }

		/// <summary>
		/// Operation duration in milliseconds
		/// </summary>
		[Column("duration_ms")]
		public double DurationMs { get; init; }

		/// <summary>
		/// Command name (find, update, aggregate, ...)
		/// </summary>
		[Column("command")]
		public string Command { get; init; } = String.Empty;

		/// <summary>
		/// Target collection
		/// </summary>
		[Column("collection")]
		public string Collection { get; init; } = String.Empty;

		/// <summary>
		/// User or service account which issued the operation; "(server)" for background work
		/// </summary>
		[Column("user")]
		public string User { get; init; } = String.Empty;

		/// <summary>
		/// HTTP method of the originating route, when issued from a request
		/// </summary>
		[Column("method")]
		public string Method { get; init; } = String.Empty;

		/// <summary>
		/// Route template of the originating request
		/// </summary>
		[Column("route")]
		public string Route { get; init; } = String.Empty;

		/// <summary>
		/// Trace id linking to the originating request's distributed trace
		/// </summary>
		[Column("trace_id")]
		public string TraceId { get; init; } = String.Empty;

		/// <summary>
		/// Constructor
		/// </summary>
		public DatabaseSlowOperationTelemetry() : base(DefaultEventName, CurrentSchemaVersion)
		{
		}
	}
}
