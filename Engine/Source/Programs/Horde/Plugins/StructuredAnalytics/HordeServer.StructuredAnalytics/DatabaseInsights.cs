// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace HordeServer.Analytics
{
	/// <summary>
	/// Aggregated database load for one user or service account over a query window. Produced by
	/// grouping the per-interval operation aggregates in the database operations telemetry table.
	/// Property names match the SQL column aliases so Dapper maps rows without explicit column
	/// attributes.
	/// </summary>
	public class DatabaseConsumerSummary
	{
		/// <summary>
		/// User or service account which issued the operations; "(server)" for background work
		/// </summary>
		public string User { get; init; } = String.Empty;

		/// <summary>
		/// Total number of database operations in the window
		/// </summary>
		public long OpCount { get; init; }

		/// <summary>
		/// Sum of operation durations in the window, in milliseconds
		/// </summary>
		public double TotalDurationMs { get; init; }

		/// <summary>
		/// Longest single operation in the window, in milliseconds
		/// </summary>
		public double MaxDurationMs { get; init; }

		/// <summary>
		/// Number of distinct REST routes the caller reached the database through
		/// </summary>
		public long NumRoutes { get; init; }

		/// <summary>
		/// Number of distinct collections the caller touched
		/// </summary>
		public long NumCollections { get; init; }
	}

	/// <summary>
	/// Aggregated database load for one (user, REST route, collection, command) pairing over a
	/// query window — the mapping from an API surface to the database work it drives. Property
	/// names match the SQL column aliases so Dapper maps rows without explicit column attributes.
	/// </summary>
	public class DatabaseQuerySummary
	{
		/// <summary>
		/// User or service account which issued the operations; "(server)" for background work
		/// </summary>
		public string User { get; init; } = String.Empty;

		/// <summary>
		/// HTTP method of the originating route, when issued from a request
		/// </summary>
		public string Method { get; init; } = String.Empty;

		/// <summary>
		/// Route template of the originating request (eg. /api/v1/jobs/{jobId})
		/// </summary>
		public string Route { get; init; } = String.Empty;

		/// <summary>
		/// Target collection
		/// </summary>
		public string Collection { get; init; } = String.Empty;

		/// <summary>
		/// Command name (find, update, aggregate, ...)
		/// </summary>
		public string Command { get; init; } = String.Empty;

		/// <summary>
		/// Total number of database operations in the window
		/// </summary>
		public long OpCount { get; init; }

		/// <summary>
		/// Sum of operation durations in the window, in milliseconds
		/// </summary>
		public double TotalDurationMs { get; init; }

		/// <summary>
		/// Longest single operation in the window, in milliseconds
		/// </summary>
		public double MaxDurationMs { get; init; }
	}
}
