// Copyright Epic Games, Inc. All Rights Reserved.

namespace HordeServer.Tests
{
	/// <summary>
	/// Tests for Lore feature flags in LoreConfig.
	/// Uses [DataRow] parameterization to test both enabled and disabled states.
	/// Note that whether the service runs at all is not one of these: that is boot-time
	/// config on LoreServerConfig, through the inherited PluginServerConfig.Enabled.
	/// </summary>
	[TestClass]
	public class LoreFeatureFlagTests
	{
		#region Default Value Tests

		[TestMethod]
		public void UseRevisionListApi_DefaultsFalse()
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig();

			// Assert
			Assert.IsFalse(config.UseRevisionListApi, "UseRevisionListApi should default to false");
		}

		[TestMethod]
		public void EnableConnectionPooling_DefaultsTrue()
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig();

			// Assert
			Assert.IsTrue(config.EnableConnectionPooling, "EnableConnectionPooling should default to true");
		}

		[TestMethod]
		public void ConnectionPoolMaxSize_Defaults10()
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig();

			// Assert
			Assert.AreEqual(10, config.ConnectionPoolMaxSize, "ConnectionPoolMaxSize should default to 10");
		}

		[TestMethod]
		public void ConnectionLifetimeMinutes_Defaults60()
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig();

			// Assert
			Assert.AreEqual(60, config.ConnectionLifetimeMinutes, "ConnectionLifetimeMinutes should default to 60");
		}

		[TestMethod]
		public void EnablePreflightBranchResolution_DefaultsTrue()
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig();

			// Assert
			Assert.IsTrue(config.EnablePreflightBranchResolution, "EnablePreflightBranchResolution should default to true");
		}

		[TestMethod]
		public void BranchCacheDurationMinutes_Defaults2()
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig();

			// Assert
			Assert.AreEqual(2, config.BranchCacheDurationMinutes, "BranchCacheDurationMinutes should default to 2");
		}

		[TestMethod]
		public void UserCacheSizeLimit_Defaults2000()
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig();

			// Assert
			Assert.AreEqual(2000, config.UserCacheSizeLimit, "UserCacheSizeLimit should default to 2000");
		}

		[TestMethod]
		public void EnableUserCaching_DefaultsTrue()
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig();

			// Assert
			Assert.IsTrue(config.EnableUserCaching, "EnableUserCaching should default to true");
		}

		#endregion

		#region Flag Override Tests (DataRow Parameterization)

		[TestMethod]
		[DataRow(true)]
		[DataRow(false)]
		public void UseRevisionListApi_CanBeSet(bool value)
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.UseRevisionListApi = value;

			// Assert
			Assert.AreEqual(value, config.UseRevisionListApi);
		}

		[TestMethod]
		[DataRow(true)]
		[DataRow(false)]
		public void EnableConnectionPooling_CanBeSet(bool value)
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.EnableConnectionPooling = value;

			// Assert
			Assert.AreEqual(value, config.EnableConnectionPooling);
		}

		[TestMethod]
		[DataRow(1)]
		[DataRow(5)]
		[DataRow(10)]
		[DataRow(50)]
		public void ConnectionPoolMaxSize_CanBeSet(int value)
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.ConnectionPoolMaxSize = value;

			// Assert
			Assert.AreEqual(value, config.ConnectionPoolMaxSize);
		}

		[TestMethod]
		[DataRow(1)]
		[DataRow(30)]
		[DataRow(60)]
		[DataRow(120)]
		public void ConnectionLifetimeMinutes_CanBeSet(int value)
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.ConnectionLifetimeMinutes = value;

			// Assert
			Assert.AreEqual(value, config.ConnectionLifetimeMinutes);
		}

		[TestMethod]
		[DataRow(true)]
		[DataRow(false)]
		public void EnablePreflightBranchResolution_CanBeSet(bool value)
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.EnablePreflightBranchResolution = value;

			// Assert
			Assert.AreEqual(value, config.EnablePreflightBranchResolution);
		}

		[TestMethod]
		[DataRow(1)]
		[DataRow(2)]
		[DataRow(5)]
		[DataRow(10)]
		public void BranchCacheDurationMinutes_CanBeSet(int value)
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.BranchCacheDurationMinutes = value;

			// Assert
			Assert.AreEqual(value, config.BranchCacheDurationMinutes);
		}

		[TestMethod]
		[DataRow(100)]
		[DataRow(1000)]
		[DataRow(2000)]
		[DataRow(5000)]
		public void UserCacheSizeLimit_CanBeSet(int value)
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.UserCacheSizeLimit = value;

			// Assert
			Assert.AreEqual(value, config.UserCacheSizeLimit);
		}

		[TestMethod]
		[DataRow(true)]
		[DataRow(false)]
		public void EnableUserCaching_CanBeSet(bool value)
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.EnableUserCaching = value;

			// Assert
			Assert.AreEqual(value, config.EnableUserCaching);
		}

		#endregion

		#region Flag Combination Tests

		[TestMethod]
		[DataRow(true, true)]
		[DataRow(true, false)]
		[DataRow(false, true)]
		[DataRow(false, false)]
		public void RevisionListApiAndPooling_CombinationWorks(bool useRevisionListApi, bool enablePooling)
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig
			{
				UseRevisionListApi = useRevisionListApi,
				EnableConnectionPooling = enablePooling
			};

			// Assert - Verify both flags are set independently
			Assert.AreEqual(useRevisionListApi, config.UseRevisionListApi);
			Assert.AreEqual(enablePooling, config.EnableConnectionPooling);
		}

		[TestMethod]
		[DataRow(true, true)]
		[DataRow(true, false)]
		[DataRow(false, true)]
		[DataRow(false, false)]
		public void CachingFlags_CombinationWorks(bool enableUserCaching, bool enableBranchResolution)
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig
			{
				EnableUserCaching = enableUserCaching,
				EnablePreflightBranchResolution = enableBranchResolution
			};

			// Assert - Verify both flags are set independently
			Assert.AreEqual(enableUserCaching, config.EnableUserCaching);
			Assert.AreEqual(enableBranchResolution, config.EnablePreflightBranchResolution);
		}

		[TestMethod]
		public void AllFlags_CanBeSetSimultaneously()
		{
			// Arrange & Act
			LoreConfig config = new LoreConfig
			{
				UseRevisionListApi = true,
				EnableConnectionPooling = false,
				ConnectionPoolMaxSize = 25,
				ConnectionLifetimeMinutes = 30,
				EnablePreflightBranchResolution = false,
				BranchCacheDurationMinutes = 5,
				UserCacheSizeLimit = 3000,
				EnableUserCaching = false
			};

			// Assert - Verify all flags are set correctly
			Assert.IsTrue(config.UseRevisionListApi);
			Assert.IsFalse(config.EnableConnectionPooling);
			Assert.AreEqual(25, config.ConnectionPoolMaxSize);
			Assert.AreEqual(30, config.ConnectionLifetimeMinutes);
			Assert.IsFalse(config.EnablePreflightBranchResolution);
			Assert.AreEqual(5, config.BranchCacheDurationMinutes);
			Assert.AreEqual(3000, config.UserCacheSizeLimit);
			Assert.IsFalse(config.EnableUserCaching);
		}

		#endregion

		#region Boundary Tests

		[TestMethod]
		public void ConnectionPoolMaxSize_HandlesZero()
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.ConnectionPoolMaxSize = 0;

			// Assert - Zero should be allowed (may disable pooling)
			Assert.AreEqual(0, config.ConnectionPoolMaxSize);
		}

		[TestMethod]
		public void ConnectionLifetimeMinutes_HandlesZero()
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.ConnectionLifetimeMinutes = 0;

			// Assert - Zero should be allowed (immediate expiry)
			Assert.AreEqual(0, config.ConnectionLifetimeMinutes);
		}

		[TestMethod]
		public void BranchCacheDurationMinutes_HandlesZero()
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.BranchCacheDurationMinutes = 0;

			// Assert - Zero should be allowed (no caching)
			Assert.AreEqual(0, config.BranchCacheDurationMinutes);
		}

		[TestMethod]
		public void UserCacheSizeLimit_HandlesZero()
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.UserCacheSizeLimit = 0;

			// Assert - Zero should be allowed (no caching)
			Assert.AreEqual(0, config.UserCacheSizeLimit);
		}

		[TestMethod]
		public void ConnectionPoolMaxSize_HandlesLargeValue()
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.ConnectionPoolMaxSize = 1000;

			// Assert
			Assert.AreEqual(1000, config.ConnectionPoolMaxSize);
		}

		[TestMethod]
		public void UserCacheSizeLimit_HandlesLargeValue()
		{
			// Arrange
			LoreConfig config = new LoreConfig();

			// Act
			config.UserCacheSizeLimit = 100000;

			// Assert
			Assert.AreEqual(100000, config.UserCacheSizeLimit);
		}

		#endregion

		#region Config Validation Documentation Tests

		[TestMethod]
		public void DefaultConfiguration_IsProductionReady()
		{
			// This test documents and verifies the production-ready defaults
			LoreConfig config = new LoreConfig();

			// Conservative API usage by default (legacy iteration)
			Assert.IsFalse(config.UseRevisionListApi, "RevisionList API should be opt-in");

			// Pooling enabled with sensible limits
			Assert.IsTrue(config.EnableConnectionPooling, "Pooling should be enabled for performance");
			Assert.AreEqual(10, config.ConnectionPoolMaxSize, "Pool size should be moderate (10)");
			Assert.AreEqual(60, config.ConnectionLifetimeMinutes, "Connections should refresh hourly");

			// Caching enabled with sensible TTLs
			Assert.IsTrue(config.EnableUserCaching, "User caching should be enabled");
			Assert.AreEqual(2000, config.UserCacheSizeLimit, "User cache should hold 2000 entries");
			Assert.AreEqual(2, config.BranchCacheDurationMinutes, "Branch cache should be short-lived (2 min)");

			// Preflight resolution enabled
			Assert.IsTrue(config.EnablePreflightBranchResolution, "Branch resolution should be enabled");
		}

		[TestMethod]
		public void MinimalConfiguration_ForTesting()
		{
			// Document a minimal configuration suitable for testing/debugging
			LoreConfig config = new LoreConfig
			{
				EnableConnectionPooling = false,  // Simpler for debugging
				ConnectionPoolMaxSize = 1,
				EnableUserCaching = false,  // Fresh lookups every time
				EnablePreflightBranchResolution = false  // Skip branch resolution
			};

			Assert.IsFalse(config.EnableConnectionPooling);
			Assert.IsFalse(config.EnableUserCaching);
			Assert.IsFalse(config.EnablePreflightBranchResolution);
		}

		[TestMethod]
		public void HighPerformanceConfiguration_ForProduction()
		{
			// Document a high-performance configuration for production
			LoreConfig config = new LoreConfig
			{
				UseRevisionListApi = true,  // Efficient API if server supports it
				EnableConnectionPooling = true,
				ConnectionPoolMaxSize = 20,  // More connections for high load
				ConnectionLifetimeMinutes = 30,  // Refresh more often
				EnableUserCaching = true,
				UserCacheSizeLimit = 5000,  // Larger cache
				BranchCacheDurationMinutes = 5  // Longer cache duration
			};

			Assert.IsTrue(config.UseRevisionListApi);
			Assert.AreEqual(20, config.ConnectionPoolMaxSize);
			Assert.AreEqual(5000, config.UserCacheSizeLimit);
		}

		#endregion

		#region Helper Method Tests

		/// <summary>
		/// Helper factory for creating test configurations with specific flag values.
		/// </summary>
		private static LoreConfig CreateTestConfig(
			bool useRevisionListApi = false,
			bool enableConnectionPooling = true,
			int connectionPoolMaxSize = 10,
			int connectionLifetimeMinutes = 60,
			bool enablePreflightBranchResolution = true,
			int branchCacheDurationMinutes = 2,
			int userCacheSizeLimit = 2000,
			bool enableUserCaching = true)
		{
			return new LoreConfig
			{
				UseRevisionListApi = useRevisionListApi,
				EnableConnectionPooling = enableConnectionPooling,
				ConnectionPoolMaxSize = connectionPoolMaxSize,
				ConnectionLifetimeMinutes = connectionLifetimeMinutes,
				EnablePreflightBranchResolution = enablePreflightBranchResolution,
				BranchCacheDurationMinutes = branchCacheDurationMinutes,
				UserCacheSizeLimit = userCacheSizeLimit,
				EnableUserCaching = enableUserCaching
			};
		}

		[TestMethod]
		public void CreateTestConfig_MatchesExplicitConstruction()
		{
			// Verify the helper method produces the same result as explicit construction
			LoreConfig helperConfig = CreateTestConfig(
				useRevisionListApi: true,
				connectionPoolMaxSize: 15);

			LoreConfig explicitConfig = new LoreConfig
			{
				UseRevisionListApi = true,
				EnableConnectionPooling = true,
				ConnectionPoolMaxSize = 15,
				ConnectionLifetimeMinutes = 60,
				EnablePreflightBranchResolution = true,
				BranchCacheDurationMinutes = 2,
				UserCacheSizeLimit = 2000,
				EnableUserCaching = true
			};

			Assert.AreEqual(explicitConfig.UseRevisionListApi, helperConfig.UseRevisionListApi);
			Assert.AreEqual(explicitConfig.ConnectionPoolMaxSize, helperConfig.ConnectionPoolMaxSize);
		}

		#endregion
	}
}
