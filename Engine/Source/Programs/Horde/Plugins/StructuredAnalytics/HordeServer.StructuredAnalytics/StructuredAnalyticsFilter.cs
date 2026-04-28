// Copyright Epic Games, Inc. All Rights Reserved.

using System.Data;
using System.Data.Odbc;
using System.Text;
using EpicGames.Horde.Streams;

namespace HordeServer.Analytics
{
	/// <summary>
	/// Fluent builder for constructing SQL WHERE clauses with parameterized queries.
	/// </summary>
	public class WhereClauseBuilder
	{
		private readonly List<string> _clauses = new();
		private readonly List<OdbcParameter> _parameters = new();
		private readonly StringBuilder _currentGroup = new();
		private string _pendingOperator = String.Empty;

		/// <summary>
		/// Adds an AND condition.
		/// </summary>
		/// <param name="column">The column name.</param>
		/// <param name="op">The operator (e.g., "=", ">=", "LIKE").</param>
		/// <param name="value">The parameter value.</param>
		/// <param name="odbcType">The ODBC type of the parameter.</param>
		public WhereClauseBuilder And(string column, string op, object value, OdbcType odbcType)
		{
			if (NeedsOperator())
			{
				_pendingOperator = " AND ";
			}

			AppendCondition(column, op, value, odbcType);

			return this;
		}

		/// <summary>
		/// Adds an OR condition.
		/// </summary>
		/// <param name="column">The column name.</param>
		/// <param name="op">The operator (e.g., "=", ">=", "LIKE").</param>
		/// <param name="value">The parameter value.</param>
		/// <param name="odbcType">The ODBC type of the parameter.</param>
		public WhereClauseBuilder Or(string column, string op, object value, OdbcType odbcType)
		{
			if (NeedsOperator())
			{
				_pendingOperator = " OR ";
			}

			AppendCondition(column, op, value, odbcType);

			return this;
		}

		/// <summary>
		/// Adds an AND IS NOT NULL condition.
		/// </summary>
		/// <param name="column">The column name.</param>
		public WhereClauseBuilder AndIsNotNull(string column)
		{
			if (NeedsOperator())
			{
				_pendingOperator = " AND ";
			}

			_currentGroup.Append(_pendingOperator);
			_currentGroup.Append($"{column} IS NOT NULL");
			_pendingOperator = String.Empty;

			return this;
		}

		/// <summary>
		/// Adds an AND IS NULL condition.
		/// </summary>
		/// <param name="column">The column name.</param>
		public WhereClauseBuilder AndIsNull(string column)
		{
			if (NeedsOperator())
			{
				_pendingOperator = " AND ";
			}

			_currentGroup.Append(_pendingOperator);
			_currentGroup.Append($"{column} IS NULL");
			_pendingOperator = String.Empty;

			return this;
		}

		/// <summary>
		/// Conditionally adds an AND condition.
		/// </summary>
		/// <param name="condition">Whether to add the condition.</param>
		/// <param name="column">The column name.</param>
		/// <param name="op">The operator.</param>
		/// <param name="value">The parameter value.</param>
		/// <param name="odbcType">The ODBC type of the parameter.</param>
		public WhereClauseBuilder AndIf(bool condition, string column, string op, object value, OdbcType odbcType)
		{
			if (condition)
			{
				And(column, op, value, odbcType);
			}

			return this;
		}

		/// <summary>
		/// Conditionally adds an AND condition for non-null/empty strings.
		/// </summary>
		/// <param name="value">The value to check and use.</param>
		/// <param name="column">The column name.</param>
		/// <param name="odbcType">The ODBC type of the parameter.</param>
		public WhereClauseBuilder AndIfNotEmpty(string? value, string column, OdbcType odbcType = OdbcType.VarChar)
		{
			if (!String.IsNullOrEmpty(value))
			{
				And(column, "=", value, odbcType);
			}

			return this;
		}

		/// <summary>
		/// Conditionally adds an AND condition for non-null values.
		/// </summary>
		/// <typeparam name="T">The value type.</typeparam>
		/// <param name="value">The nullable value to check and use.</param>
		/// <param name="column">The column name.</param>
		/// <param name="op">The operator.</param>
		/// <param name="odbcType">The ODBC type of the parameter.</param>
		public WhereClauseBuilder AndIfNotNull<T>(T? value, string column, string op, OdbcType odbcType) where T : struct
		{
			if (value.HasValue)
			{
				And(column, op, value.Value, odbcType);
			}

			return this;
		}

		/// <summary>
		/// Starts a grouped expression with AND (opens parenthesis).
		/// </summary>
		public WhereClauseBuilder BeginGroupAnd()
		{
			FlushCurrentGroup();

			if (_clauses.Count > 0 && _clauses[_clauses.Count - 1] != "(")
			{
				_clauses.Add(" AND ");
			}

			_clauses.Add("(");

			return this;
		}

		/// <summary>
		/// Starts a grouped expression with OR (opens parenthesis).
		/// </summary>
		public WhereClauseBuilder BeginGroupOr()
		{
			FlushCurrentGroup();

			if (_clauses.Count > 0 && _clauses[_clauses.Count - 1] != "(")
			{
				_clauses.Add(" OR ");
			}

			_clauses.Add("(");

			return this;
		}

		/// <summary>
		/// Ends a grouped expression (closes parenthesis).
		/// </summary>
		public WhereClauseBuilder EndGroup()
		{
			FlushCurrentGroup();
			_clauses.Add(")");

			return this;
		}

		/// <summary>
		/// Builds the final WHERE clause result.
		/// </summary>
		/// <returns>A <see cref="WhereClauseResult"/> containing the clause and parameters.</returns>
		public WhereClauseResult Build()
		{
			FlushCurrentGroup();

			if (_clauses.Count == 0)
			{
				return new WhereClauseResult(String.Empty, _parameters);
			}

			string clause = "WHERE " + String.Join("", _clauses);

			return new WhereClauseResult(clause, new List<OdbcParameter>(_parameters));
		}

		/// <summary>
		/// Creates a builder initialized with an existing <see cref="WhereClauseResult"/>.
		/// </summary>
		/// <param name="existing">The existing result to extend.</param>
		/// <returns>A new builder with the existing clause and parameters.</returns>
		public static WhereClauseBuilder From(WhereClauseResult existing)
		{
			WhereClauseBuilder builder = new WhereClauseBuilder();

			if (!String.IsNullOrEmpty(existing.Clause))
			{
				// Strip "WHERE " prefix if present
				string clause = existing.Clause.StartsWith("WHERE ", StringComparison.OrdinalIgnoreCase)
						? existing.Clause.Substring(6)
						: existing.Clause;

				builder._clauses.Add(clause);
			}

			if (existing.Parameters != null)
			{
				builder._parameters.AddRange(existing.Parameters);
			}

			return builder;
		}

		#region -- Private Methods --

		private bool NeedsOperator()
		{
			bool clausesNeedOperator = _clauses.Count > 0 && _clauses[_clauses.Count - 1] != "(";
			bool groupNeedsOperator = _currentGroup.Length > 0 && !_currentGroup.ToString().EndsWith("(", StringComparison.InvariantCulture);

			return clausesNeedOperator || groupNeedsOperator;
		}

		private void AppendCondition(string column, string op, object value, OdbcType odbcType)
		{
			_currentGroup.Append(_pendingOperator);
			_currentGroup.Append($"{column} {op} ?");

			OdbcParameter param = new OdbcParameter
			{
				OdbcType = odbcType,
				Value = value
			};
			_parameters.Add(param);

			_pendingOperator = String.Empty;
		}

		private void FlushCurrentGroup()
		{
			if (_currentGroup.Length > 0)
			{
				_clauses.Add(_currentGroup.ToString());
				_currentGroup.Clear();
			}
		}

		#endregion -- Private Methods --
	}

	/// <summary>
	/// Utility struct representing a where clause for <see cref="OdbcCommand"/>.
	/// </summary>
	public readonly struct WhereClauseResult
	{
		#region -- Public Api --

		/// <summary>
		/// The string representation of the where clause.
		/// </summary>
		public string Clause { get; }

		/// <summary>
		/// The parameters associated with the where <see cref="Clause"/>.
		/// </summary>
		public IReadOnlyList<OdbcParameter> Parameters { get; }

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="clause">The string representation of the where clause.</param>
		/// <param name="parameters">The parameters associated with the where clause.</param>
		public WhereClauseResult(string clause, IReadOnlyList<OdbcParameter> parameters)
		{
			Clause = clause;
			Parameters = parameters;
		}

		/// <summary>
		/// Applies the where clause to a provided command.
		/// </summary>
		/// <param name="command">The command to apply the where clause to.</param>
		public void ApplyTo(IDbCommand command)
		{
			if (Parameters == null)
			{
				return;
			}

			foreach (OdbcParameter parameter in Parameters)
			{
				command.Parameters.Add(parameter);
			}
		}

		#endregion -- Public Api --
	}

	/// <summary>
	/// Filter object for structured analytics queries.
	/// </summary>
	public struct StructuredAnalyticsFilter
	{
		/// <summary>
		/// The maximum record count to return from a query.
		/// </summary>
		public const int MaximumRecordCount = 10000;

		/// <summary>
		/// The default record count to return from a query.
		/// </summary>
		public const int DefaultRecordCount = 100;

		private int _recordCount;

		/// <summary>
		/// The maximum number of records to obtain.
		/// </summary>
		public int RecordCount
		{
			get => _recordCount == 0 ? DefaultRecordCount : _recordCount;
			set => _recordCount = Math.Clamp(value, 0, MaximumRecordCount);
		}

		/// <summary>
		/// The stream IDs to filter by.
		/// </summary>
		public StreamId[]? StreamIds { get; set; }

		/// <summary>
		/// The minimum date to obtain.
		/// </summary>
		public DateTime? MinDate { get; set; }

		/// <summary>
		/// The maximum date to obtain.
		/// </summary>
		public DateTime? MaxDate { get; set; }

		/// <summary>
		/// The minimum schema version to filter by.
		/// </summary>
		public int? MinSchemaVersion { get; set; }

		/// <summary>
		/// Constructs a <see cref="WhereClauseResult"/> based on the AND of every enabled filter parameter.
		/// </summary>
		/// <param name="streamIdColumn">The column name for stream ID filtering.</param>
		/// <param name="dateColumn">The column name for date filtering (optional).</param>
		/// <param name="schemaVersionColumn">The column name for schema version filtering (optional).</param>
		/// <returns>A where clause result containing the sql where clause, and the <see cref="OdbcParameter"/> array associated with.</returns>
		public WhereClauseResult BuildWhereClause(string streamIdColumn, string? dateColumn = null, string? schemaVersionColumn = null)
		{
			WhereClauseBuilder builder = new WhereClauseBuilder();

			// Add stream ID filter
			if (StreamIds != null && StreamIds.Length > 0)
			{
				builder.BeginGroupAnd();

				for (int i = 0; i < StreamIds.Length; ++i)
				{
					builder.Or(streamIdColumn, "=", StreamIds[i].ToString(), OdbcType.VarChar);
				}

				builder.EndGroup();
			}

			// Add date filters
			if (!String.IsNullOrEmpty(dateColumn))
			{
				builder.AndIfNotNull(MinDate, dateColumn, ">=", OdbcType.DateTime);
				builder.AndIfNotNull(MaxDate, dateColumn, "<=", OdbcType.DateTime);
			}

			// Add schema version filter
			if (!String.IsNullOrEmpty(schemaVersionColumn))
			{
				builder.AndIfNotNull(MinSchemaVersion, schemaVersionColumn, ">=", OdbcType.Int);
			}

			return builder.Build();
		}
	}
}
