// Copyright Epic Games, Inc. All Rights Reserved.

using System.Data;
using System.Data.Common;

namespace HordeServer.Dialects
{
	/// <summary>
	/// Hybrid SQL dialect for the "ClickHouse via the clickhouse-odbc driver" deployment shape: ODBC-style positional <c>?</c> placeholders (because the driver binds positionally and ClickHouse never sees the placeholder text), but ClickHouse-style identifier handling (backtick quoting for table names that contain dots, otherwise pass-through).
	/// </summary>
	public sealed class ClickHouseOdbcDialect : ISqlDialect
	{
		/// <inheritdoc/>
		public string FormatParameterPlaceholder(string canonicalName, DbType dbType) => "?";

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
			// Match ClickHouse's table-naming rules: dotted table names need backtick quoting
			// so the dot inside the name isn't read as a database/table separator.
			// Schema name is the database; never quoted.
			bool tableContainsDot = tableName.Contains('.', StringComparison.InvariantCultureIgnoreCase);

			if (String.IsNullOrEmpty(schemaName))
			{
				return tableContainsDot ? $"`{tableName}`" : tableName;
			}

			return tableContainsDot ? $"{schemaName}.`{tableName}`" : $"{schemaName}.{tableName}";
		}
	}
}
