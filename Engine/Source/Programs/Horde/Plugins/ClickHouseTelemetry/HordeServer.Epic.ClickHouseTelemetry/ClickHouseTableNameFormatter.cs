// Copyright Epic Games, Inc. All Rights Reserved.

using HordeServer.Analytics;

namespace HordeServer.ClickHouseTelemetry
{
	/// <summary>
	/// Table name formatter for ClickHouse.
	/// Uses backtick quoting for table names containing dots.
	/// </summary>
	public class ClickHouseTableNameFormatter : ITableNameFormatter
	{
		/// <inheritdoc/>
		public string FormatTableName(string? schema, string tableName)
		{
			// ClickHouse requires backtick quoting for identifiers with dots
			// e.g., ingest.`horde.state_job_summary`
			if (String.IsNullOrEmpty(schema))
			{
				if (tableName.Contains('.', StringComparison.InvariantCultureIgnoreCase))
				{
					return $"`{tableName}`";
				}
				return tableName;
			}

			if (tableName.Contains('.', StringComparison.InvariantCultureIgnoreCase))
			{
				return $"{schema}.`{tableName}`";
			}

			return $"{schema}.{tableName}";
		}
	}
}
