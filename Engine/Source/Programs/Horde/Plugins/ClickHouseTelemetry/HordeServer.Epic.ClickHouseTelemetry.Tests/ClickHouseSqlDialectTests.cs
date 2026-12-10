// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using HordeServer.Dialects;

namespace HordeServer.ClickHouseTelemetry.Tests
{
	/// <summary>
	/// Tests for ClickHouseSqlDialect.FormatTableName. The dialect has two constructors on purpose:
	/// writers resolve the database themselves (they need it for DDL too) and pass the result through
	/// verbatim, while readers hand in a resolver so a query lands on the same database the sink wrote to.
	/// </summary>
	[TestClass]
	public class ClickHouseSqlDialectTests
	{
		#region -- Verbatim (writer) Constructor --

		[TestMethod]
		public void FormatTableName_NoResolverAndNullSchema_LeavesTableUnqualified()
		{
			// Arrange — unqualified resolves against the connection's own database
			ClickHouseSqlDialect dialect = new ClickHouseSqlDialect();

			// Act
			string formatted = dialect.FormatTableName(null, "state_job_summary");

			// Assert
			Assert.AreEqual("state_job_summary", formatted);
		}

		[TestMethod]
		public void FormatTableName_NoResolverAndEmptySchema_LeavesTableUnqualified()
		{
			// Arrange
			ClickHouseSqlDialect dialect = new ClickHouseSqlDialect();

			// Act
			string formatted = dialect.FormatTableName("", "state_job_summary");

			// Assert
			Assert.AreEqual("state_job_summary", formatted);
		}

		[TestMethod]
		public void FormatTableName_NoResolver_UsesSchemaNameVerbatim()
		{
			// Arrange
			ClickHouseSqlDialect dialect = new ClickHouseSqlDialect();

			// Act
			string formatted = dialect.FormatTableName("pinned_db", "state_job_summary");

			// Assert
			Assert.AreEqual("pinned_db.state_job_summary", formatted);
		}

		#endregion -- Verbatim (writer) Constructor --

		#region -- Resolver (reader) Constructor --

		[TestMethod]
		public void FormatTableName_Resolver_DecidesTheDatabase()
		{
			// Arrange — the resolver owns the precedence, so its answer wins over the requested schema
			ClickHouseSqlDialect dialect = new ClickHouseSqlDialect(_ => "pinned_db");

			// Act
			string formatted = dialect.FormatTableName("schema_db", "state_job_summary");

			// Assert
			Assert.AreEqual("pinned_db.state_job_summary", formatted);
		}

		[TestMethod]
		public void FormatTableName_Resolver_ReceivesCallersSchemaName()
		{
			// Arrange
			string? observed = "not called";
			ClickHouseSqlDialect dialect = new ClickHouseSqlDialect(schemaName =>
			{
				observed = schemaName;
				return "pinned_db";
			});

			// Act
			dialect.FormatTableName("schema_db", "state_job_summary");

			// Assert
			Assert.AreEqual("schema_db", observed);
		}

		[TestMethod]
		public void FormatTableName_ResolverReturnsNull_LeavesTableUnqualified()
		{
			// Arrange
			ClickHouseSqlDialect dialect = new ClickHouseSqlDialect(_ => null);

			// Act
			string formatted = dialect.FormatTableName("schema_db", "state_job_summary");

			// Assert
			Assert.AreEqual("state_job_summary", formatted);
		}

		[TestMethod]
		public void FormatTableName_ResolverIsInvokedPerCall()
		{
			// Arrange — read per call so a config reload applies without rebuilding the dialect
			int calls = 0;
			ClickHouseSqlDialect dialect = new ClickHouseSqlDialect(_ =>
			{
				calls++;
				return $"db_{calls}";
			});

			// Act
			string first = dialect.FormatTableName(null, "events");
			string second = dialect.FormatTableName(null, "events");

			// Assert
			Assert.AreEqual("db_1.events", first);
			Assert.AreEqual("db_2.events", second);
		}

		#endregion -- Resolver (reader) Constructor --

		#region -- Logical To Physical Table Names --

		[TestMethod]
		public void FormatTableName_DotsInTableName_BecomeUnderscores()
		{
			// Arrange — ClickHouse reads a dot as a database separator, so "horde.state_job_summary"
			// would otherwise parse as database "horde"
			ClickHouseSqlDialect dialect = new ClickHouseSqlDialect();

			// Act
			string formatted = dialect.FormatTableName(null, "horde.state_job_summary");

			// Assert
			Assert.AreEqual("horde_state_job_summary", formatted);
		}

		[TestMethod]
		public void FormatTableName_DotsInTableName_KeepDatabaseSeparator()
		{
			// Arrange
			ClickHouseSqlDialect dialect = new ClickHouseSqlDialect();

			// Act
			string formatted = dialect.FormatTableName("pinned_db", "horde.state_job_summary");

			// Assert
			Assert.AreEqual("pinned_db.horde_state_job_summary", formatted);
		}

		#endregion -- Logical To Physical Table Names --
	}
}
