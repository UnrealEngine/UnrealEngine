// Copyright Epic Games, Inc. All Rights Reserved.

using System.Data;
using System.Data.Common;

namespace HordeServer.Dialects
{
	/// <summary>
	/// SQL dialect for ClickHouse's native ADO.NET driver. Emits parameter placeholders as <c>{name:Type}</c> per ClickHouse's HTTP/native protocol convention, quotes identifiers with backticks (matching <c>ClickHouseTableNameFormatter</c>'s output), and binds values via the command's own <see cref="DbCommand.CreateParameter"/> factory so the driver materialises <c>ClickHouseParameter</c> instances.
	/// </summary>
	public sealed class ClickHouseSqlDialect : ISqlDialect
	{
		/// <inheritdoc/>
		public string FormatParameterPlaceholder(string canonicalName, DbType dbType)
		{
			string clickHouseTypeName = MapDbTypeToClickHouseTypeName(dbType);
			return $"{{{canonicalName}:{clickHouseTypeName}}}";
		}

		/// <inheritdoc/>
		public void AddParameter(DbCommand command, string canonicalName, object? value, DbType dbType)
		{
			DbParameter parameter = command.CreateParameter();
			parameter.ParameterName = canonicalName;
			parameter.DbType = dbType;
			parameter.Value = value ?? DBNull.Value;
			command.Parameters.Add(parameter);
		}

		/// <inheritdoc/>
		public string QuoteIdentifier(string identifier) => $"`{identifier}`";

		/// <inheritdoc/>
		public string FormatTableName(string? schemaName, string tableName)
		{
			// ClickHouse requires backtick quoting for identifiers with dots
			// e.g., ingest.`horde.state_job_summary`
			bool tableContainsDot = tableName.Contains('.', StringComparison.InvariantCultureIgnoreCase);

			if (String.IsNullOrEmpty(schemaName))
			{
				return tableContainsDot ? $"`{tableName}`" : tableName;
			}

			return tableContainsDot ? $"{schemaName}.`{tableName}`" : $"{schemaName}.{tableName}";
		}

		/// <summary>
		/// Maps a <see cref="DbType"/> to the ClickHouse type name used in <c>{name:Type}</c> placeholders. Covers the types used by today's analytics queries (per the Phase 0 audit); additional types can be added when new queries demand them.
		/// </summary>
		private static string MapDbTypeToClickHouseTypeName(DbType dbType) => dbType switch
		{
			DbType.AnsiString or DbType.String or DbType.AnsiStringFixedLength or DbType.StringFixedLength => "String",
			DbType.Int32 => "Int32",
			DbType.Int64 => "Int64",
			DbType.Int16 => "Int16",
			DbType.Byte => "UInt8",
			DbType.Boolean => "UInt8",
			DbType.Single => "Float32",
			DbType.Double => "Float64",
			DbType.Decimal => "Decimal128(9)",
			DbType.DateTime or DbType.DateTime2 => "DateTime64(3)",
			DbType.DateTimeOffset => "DateTime64(3, 'UTC')",
			DbType.Date => "Date",
			DbType.Guid => "UUID",
			_ => "String"
		};
	}
}
