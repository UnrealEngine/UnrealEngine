// Copyright Epic Games, Inc. All Rights Reserved.

namespace HordeServer.Analytics
{
	/// <summary>
	/// Table name formatter for standard SQL.
	/// Uses standard dot notation without special quoting.
	/// </summary>
	public class StandardTableNameFormatter : ITableNameFormatter
	{
		/// <inheritdoc/>
		public string FormatTableName(string? schema, string tableName)
		{
			if (String.IsNullOrEmpty(schema))
			{
				return tableName;
			}

			return $"{schema}.{tableName}";
		}
	}
}
