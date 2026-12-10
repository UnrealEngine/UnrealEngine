// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using HordeServer.Acls;
using HordeServer.Plugins;

namespace HordeServer.ClickHouseTelemetry.Tests
{
	/// <summary>
	/// Tests for ClickHouseTelemetryConfig's database resolution: which database a telemetry table lands
	/// in given a connection string, a schema's requested name, and the configured default.
	/// </summary>
	[TestClass]
	public class ClickHouseTelemetryConfigTests
	{
		const string DefaultDatabase = "horde_telemetry";

		static PluginConfigOptions PostLoadOptions()
		{
			return new PluginConfigOptions(ConfigVersion.None, Array.Empty<IPluginConfig>(), new AclConfig());
		}

		/// <summary>
		/// Builds a config the way the server does: properties bound, then PostLoad. Tests that care about
		/// the un-PostLoaded path construct the config directly instead.
		/// </summary>
		static ClickHouseTelemetryConfig CreateConfig(string connectionString)
		{
			ClickHouseTelemetryConfig config = new ClickHouseTelemetryConfig
			{
				ConnectionString = connectionString,
				DefaultDatabaseName = DefaultDatabase
			};
			config.PostLoad(PostLoadOptions());
			return config;
		}

		#region -- Precedence --

		[TestMethod]
		public void ResolveDatabaseName_ConnectionStringDatabase_OverridesSchemaName()
		{
			// Arrange
			ClickHouseTelemetryConfig config = CreateConfig("Host=localhost;Port=8123;Database=pinned_db");

			// Act
			string databaseName = config.ResolveDatabaseName("schema_db");

			// Assert
			Assert.AreEqual("pinned_db", databaseName);
		}

		[TestMethod]
		public void ResolveDatabaseName_ConnectionStringDatabase_OverridesDefaultDatabaseName()
		{
			// Arrange
			ClickHouseTelemetryConfig config = CreateConfig("Host=localhost;Database=pinned_db");

			// Act
			string databaseName = config.ResolveDatabaseName(null);

			// Assert
			Assert.AreEqual("pinned_db", databaseName);
		}

		[TestMethod]
		public void ResolveDatabaseName_NoConnectionStringDatabase_UsesSchemaName()
		{
			// Arrange
			ClickHouseTelemetryConfig config = CreateConfig("Host=localhost;Port=8123");

			// Act
			string databaseName = config.ResolveDatabaseName("schema_db");

			// Assert
			Assert.AreEqual("schema_db", databaseName);
		}

		[TestMethod]
		public void ResolveDatabaseName_NoConnectionStringDatabaseAndNullSchemaName_UsesDefault()
		{
			// Arrange
			ClickHouseTelemetryConfig config = CreateConfig("Host=localhost;Port=8123");

			// Act
			string databaseName = config.ResolveDatabaseName(null);

			// Assert
			Assert.AreEqual(DefaultDatabase, databaseName);
		}

		[TestMethod]
		public void ResolveDatabaseName_EmptySchemaName_TreatedAsAbsent()
		{
			// Arrange — admin-authored schemas leave SchemaName optional, so "" has to behave like null
			ClickHouseTelemetryConfig config = CreateConfig("Host=localhost;Port=8123");

			// Act
			string databaseName = config.ResolveDatabaseName("");

			// Assert
			Assert.AreEqual(DefaultDatabase, databaseName);
		}

		[TestMethod]
		public void ResolveDatabaseName_EmptyConnectionString_FallsThroughToSchemaName()
		{
			// Arrange
			ClickHouseTelemetryConfig config = CreateConfig("");

			// Act
			string databaseName = config.ResolveDatabaseName("schema_db");

			// Assert
			Assert.AreEqual("schema_db", databaseName);
		}

		#endregion -- Precedence --

		#region -- Connection String Parsing --

		[TestMethod]
		public void ResolveDatabaseName_LowercaseDatabaseKey_IsRecognised()
		{
			// Arrange — DbConnectionStringBuilder keys are case-insensitive, and so is ClickHouse's driver
			ClickHouseTelemetryConfig config = CreateConfig("host=localhost;database=pinned_db");

			// Act
			string databaseName = config.ResolveDatabaseName("schema_db");

			// Assert
			Assert.AreEqual("pinned_db", databaseName);
		}

		[TestMethod]
		public void ResolveDatabaseName_EmptyDatabaseValue_TreatedAsAbsent()
		{
			// Arrange — "Database=" names no database, so the schema should still get its say
			ClickHouseTelemetryConfig config = CreateConfig("Host=localhost;Database=");

			// Act
			string databaseName = config.ResolveDatabaseName("schema_db");

			// Assert
			Assert.AreEqual("schema_db", databaseName);
		}

		[TestMethod]
		public void ResolveDatabaseName_QuotedDatabaseValue_ReadsTheQuotedContent()
		{
			// Arrange — parsing via DbConnectionStringBuilder rather than string search is what makes a
			// semicolon inside a quoted value survive
			ClickHouseTelemetryConfig config = CreateConfig("Host=localhost;Database='odd;name'");

			// Act
			string databaseName = config.ResolveDatabaseName(null);

			// Assert
			Assert.AreEqual("odd;name", databaseName);
		}

		[TestMethod]
		public void ResolveDatabaseName_MalformedConnectionString_DoesNotThrow()
		{
			// Arrange — opening the connection is what should report a bad connection string, not the
			// ingest path resolving a database name
			ClickHouseTelemetryConfig config = CreateConfig("=;;=broken=");

			// Act
			string databaseName = config.ResolveDatabaseName("schema_db");

			// Assert
			Assert.AreEqual("schema_db", databaseName);
		}

		#endregion -- Connection String Parsing --

		#region -- Memoization --

		[TestMethod]
		public void ResolveDatabaseName_ConnectionStringAssignedAfterFirstRead_IsHonoured()
		{
			// Arrange — a config built in code never runs PostLoad. Reading the resolved database before
			// ConnectionString is assigned must not latch the "no database" answer for the object's life.
			ClickHouseTelemetryConfig config = new ClickHouseTelemetryConfig { DefaultDatabaseName = DefaultDatabase };
			Assert.AreEqual("schema_db", config.ResolveDatabaseName("schema_db"));

			// Act
			config.ConnectionString = "Host=localhost;Database=pinned_db";

			// Assert
			Assert.AreEqual("pinned_db", config.ResolveDatabaseName("schema_db"));
		}

		[TestMethod]
		public void ResolveDatabaseName_ConnectionStringChangedAfterPostLoad_IsHonoured()
		{
			// Arrange
			ClickHouseTelemetryConfig config = CreateConfig("Host=localhost;Database=first_db");
			Assert.AreEqual("first_db", config.ResolveDatabaseName(null));

			// Act — a reload rebinds the property and calls PostLoad again
			config.ConnectionString = "Host=localhost;Database=second_db";
			config.PostLoad(PostLoadOptions());

			// Assert
			Assert.AreEqual("second_db", config.ResolveDatabaseName(null));
		}

		[TestMethod]
		public void ResolveDatabaseName_DatabaseRemovedFromConnectionString_FallsBackAgain()
		{
			// Arrange
			ClickHouseTelemetryConfig config = CreateConfig("Host=localhost;Database=pinned_db");
			Assert.AreEqual("pinned_db", config.ResolveDatabaseName("schema_db"));

			// Act
			config.ConnectionString = "Host=localhost";
			config.PostLoad(PostLoadOptions());

			// Assert
			Assert.AreEqual("schema_db", config.ResolveDatabaseName("schema_db"));
		}

		[TestMethod]
		public void ResolveDatabaseName_RepeatedReads_AreStable()
		{
			// Arrange — the memo is the ingest path's hot read; it must not drift between calls
			ClickHouseTelemetryConfig config = CreateConfig("Host=localhost;Database=pinned_db");

			// Act & Assert
			for (int idx = 0; idx < 3; idx++)
			{
				Assert.AreEqual("pinned_db", config.ResolveDatabaseName("schema_db"));
			}
		}

		#endregion -- Memoization --
	}
}
