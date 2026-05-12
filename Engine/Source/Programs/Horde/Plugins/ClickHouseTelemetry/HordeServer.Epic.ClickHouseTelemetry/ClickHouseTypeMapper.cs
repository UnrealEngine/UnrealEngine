// Copyright Epic Games, Inc. All Rights Reserved.

using HordeServer.Analytics.Schemas;

namespace HordeServer.ClickHouseTelemetry
{
	/// <summary>
	/// Maps fundamental schema types to ClickHouse types
	/// </summary>
	public static class ClickHouseTypeMapper
	{
		/// <summary>
		/// Maps a SchemaDataType to a ClickHouse type string
		/// </summary>
		/// <param name="dataType">The fundamental schema type</param>
		/// <param name="isNullable">Whether the type is nullable</param>
		/// <returns>The ClickHouse type string</returns>
		public static string MapToClickHouseType(SchemaDataType dataType, bool isNullable)
		{
			string baseType = dataType switch
			{
				SchemaDataType.String => "String",
				SchemaDataType.Int64 => "Int64",
				SchemaDataType.Double => "Float64",
				SchemaDataType.Bool => "Bool",
				SchemaDataType.DateTime => "DateTime64(3)", // millisecond precision
				SchemaDataType.Object => "String", // Complex objects stored as JSON string
				SchemaDataType.Array => "String", // Arrays stored as JSON string for ODBC compatibility
				_ => "String"
			};

			if (isNullable)
			{
				return $"Nullable({baseType})";
			}

			return baseType;
		}

		/// <summary>
		/// Maps a SchemaColumn to its ClickHouse type string
		/// </summary>
		public static string MapColumnToClickHouseType(SchemaColumn column)
		{
			return MapToClickHouseType(column.DataType, column.IsNullable);
		}

		/// <summary>
		/// Appends the standard metadata column definitions to a StringBuilder.
		/// These columns are added to all telemetry tables.
		/// </summary>
		/// <param name="sb">The StringBuilder to append to</param>
		public static void AppendMetadataColumnsDdl(System.Text.StringBuilder sb)
		{
			sb.AppendLine("    _telemetry_store_id String,");
			sb.AppendLine("    _app_id Nullable(String),");
			sb.AppendLine("    _app_version Nullable(String),");
			sb.AppendLine("    _app_environment Nullable(String),");
			sb.AppendLine("    _session_id Nullable(String),");
			sb.AppendLine("    _insert_time DateTime64(3),");
		}

		/// <summary>
		/// Appends the standard table options (ENGINE, ORDER BY, PARTITION BY) to a StringBuilder.
		/// </summary>
		/// <param name="sb">The StringBuilder to append to</param>
		public static void AppendTableOptionsDdl(System.Text.StringBuilder sb)
		{
			sb.AppendLine(") ENGINE = MergeTree()");
			sb.AppendLine("ORDER BY (_insert_time, _telemetry_store_id)");
			sb.AppendLine("PARTITION BY toYYYYMM(_insert_time)");
		}

		/// <summary>
		/// Gets the CREATE TABLE DDL for a schema
		/// </summary>
		public static string GetCreateTableDdl(ITelemetrySchema schema, string quotedTableName)
		{
			System.Text.StringBuilder sb = new System.Text.StringBuilder();
			sb.AppendLine($"CREATE TABLE IF NOT EXISTS {quotedTableName} (");

			// Metadata columns first
			AppendMetadataColumnsDdl(sb);

			// Schema columns
			List<SchemaColumn> columns = schema.Columns.ToList();
			for (int i = 0; i < columns.Count; i++)
			{
				SchemaColumn col = columns[i];
				string clickHouseType = MapColumnToClickHouseType(col);
				sb.Append($"    `{col.ColumnName}` {clickHouseType}");
				if (i < columns.Count - 1)
				{
					sb.Append(',');
				}
				sb.AppendLine();
			}

			AppendTableOptionsDdl(sb);

			return sb.ToString();
		}
	}
}
