// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Agents.Pools;
using HordeServer.Agents.Fleet;
using HordeServer.Agents.Pools;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using MongoDB.Bson;
using MongoDB.Bson.Serialization.Attributes;
using MongoDB.Driver;

namespace HordeServer.Tests.Agents.Pools
{
	[TestClass]
	public class PoolsControllerTest : BuildTestSetup
	{
		[TestInitialize]
		public async Task UpdateConfigAsync()
		{
			await UpdateConfigAsync(x => x.Plugins.GetComputeConfig().Pools.Clear());
		}

		[TestMethod]
		public async Task GetPoolsTestAsync()
		{
#pragma warning disable CS0618 // Type or member is obsolete
			PoolConfig poolConfig = new PoolConfig
			{
				Name = "Pool1",
			};
#pragma warning restore CS0618

			await UpdateConfigAsync(config =>
			{
				ComputeConfig computeConfig = config.Plugins.GetComputeConfig();
				computeConfig.Pools.Clear();
				computeConfig.Pools.Add(poolConfig);
			});

			ActionResult<List<object>> rawResult = await PoolsController.GetPoolsAsync();
			Assert.AreEqual(1, rawResult.Value!.Count);
			GetPoolResponse response = (rawResult.Value![0] as GetPoolResponse)!;
			Assert.AreEqual(poolConfig.Id.ToString(), response.Id);
			Assert.AreEqual(poolConfig.Name, response.Name);
		}

		[TestMethod]
		public async Task CreatePoolsTestAsync()
		{
#pragma warning disable CS0618 // Type or member is obsolete
			PoolConfig poolConfig = new PoolConfig
			{
				Name = "Pool1",
				ScaleOutCooldown = TimeSpan.FromSeconds(111),
				ScaleInCooldown = TimeSpan.FromSeconds(222),
				SizeStrategies = new List<PoolSizeStrategyInfo> { new(PoolSizeStrategy.JobQueue, "dayOfWeek == 'monday'", @"{""ScaleOutFactor"": 22.0, ""ScaleInFactor"": 33.0}", extraAgentCount: 567) },
				SizeStrategy = PoolSizeStrategy.JobQueue,
				JobQueueSettings = new JobQueueSettings(0.35, 0.85),
				FleetManagers = new List<FleetManagerInfo> { new() { Type = FleetManagerType.AwsReuse, Condition = "dayOfWeek == 'monday'" } },
			};
#pragma warning restore CS0618

			await UpdateConfigAsync(config =>
			{
				ComputeConfig computeConfig = config.Plugins.GetComputeConfig();
				computeConfig.Pools.Clear();
				computeConfig.Pools.Add(poolConfig);
			});

			IPool? pool = await PoolService.GetPoolAsync(poolConfig.Id);
			Assert.IsNotNull(pool);
			Assert.AreEqual(poolConfig.Name, pool.Name);
			Assert.AreEqual(poolConfig.ScaleOutCooldown, pool.ScaleOutCooldown!.Value);
			Assert.AreEqual(poolConfig.ScaleInCooldown, pool.ScaleInCooldown!.Value);
			Assert.AreEqual(poolConfig.JobQueueSettings.ScaleOutFactor, pool.JobQueueSettings!.ScaleOutFactor, 0.0001);
			Assert.AreEqual(poolConfig.JobQueueSettings.ScaleInFactor, pool.JobQueueSettings!.ScaleInFactor, 0.0001);
			Assert.AreEqual(1, pool.SizeStrategies?.Count ?? 0);
			Assert.AreEqual(poolConfig.SizeStrategies[0].Type, pool.SizeStrategies![0].Type);
			Assert.AreEqual(poolConfig.SizeStrategies[0].Condition!.Text, pool.SizeStrategies[0].Condition!.Text);
			Assert.AreEqual(poolConfig.SizeStrategies[0].Config, pool.SizeStrategies[0].Config);
			Assert.AreEqual(poolConfig.SizeStrategies[0].ExtraAgentCount, pool.SizeStrategies[0].ExtraAgentCount);
			Assert.AreEqual(1, pool.FleetManagers?.Count ?? 0);
			Assert.AreEqual(poolConfig.FleetManagers[0].Type, pool.FleetManagers![0].Type);
			Assert.AreEqual(poolConfig.FleetManagers[0].Condition!.Text, pool.FleetManagers[0].Condition!.Text);
			Assert.AreEqual(poolConfig.FleetManagers[0].Config, pool.FleetManagers[0].Config);
		}

		[TestMethod]
		public async Task ShadowPool_V3_CopiesV1ScalingStateToV2Async()
		{
			// Arrange: insert a V1 pool doc directly with scaling state, and ensure no V2 exists.
			// Then add the same pool ID to config at V3 (shadow pool).
			// When GetAsync is called, it should load V1 scaling state into the new V2 entry.
			PoolId poolId = new PoolId("shadow-scaling-test");
			DateTime scaleUpTime = new DateTime(2025, 1, 15, 10, 0, 0, DateTimeKind.Utc);
			DateTime scaleDownTime = new DateTime(2025, 1, 15, 8, 0, 0, DateTimeKind.Utc);

			// Insert V1 doc with scaling state directly via MongoDB
			IMongoCollection<BsonDocument> poolsV1 = MongoService.GetCollection<BsonDocument>("Pools");
			await poolsV1.InsertOneAsync(new BsonDocument
			{
				{ "_id", poolId.ToString() },
				{ "Name", "ShadowScalingTest" },
				{ "EnableAutoscaling", true },
				{ "LastScaleUpTime", scaleUpTime },
				{ "LastScaleDownTime", scaleDownTime },
				{ "LastAgentCount", 42 },
				{ "LastDesiredAgentCount", 50 },
				{ "UpdateIndex", 0 },
				{ "Workspaces", new BsonArray() },
				{ "Properties", new BsonDocument() },
			});

			// Enable V3 and add same pool to config (making it a shadow pool)
			await UpdateConfigAsync(config =>
			{
				config.Version = (int)ConfigVersion.IncrementalPoolMigration;
				ComputeConfig computeConfig = config.Plugins.GetComputeConfig();
				computeConfig.Pools.Add(new PoolConfig { Id = poolId, Name = "ShadowScalingTest" });
			});

			// Act: get the pool — should create V2 entry with V1 scaling state
			IPool? shadowPool = await PoolCollection.GetAsync(poolId);

			// Assert
			Assert.IsNotNull(shadowPool);
			Assert.AreEqual(scaleUpTime, shadowPool.LastScaleUpTime);
			Assert.AreEqual(scaleDownTime, shadowPool.LastScaleDownTime);
			Assert.AreEqual(42, shadowPool.LastAgentCount);
			Assert.AreEqual(50, shadowPool.LastDesiredAgentCount);
		}

		[TestMethod]
		public async Task ShadowPool_V3_ExistingV2NotOverwrittenAsync()
		{
			// Arrange: enable V3 first so DB pools are visible via GetAsync (default V2 skips DB)
			await UpdateConfigAsync(config =>
			{
				config.Version = (int)ConfigVersion.IncrementalPoolMigration;
			});

			// Create a DB pool and get it once to create V2 entry
			PoolConfig dbPoolConfig = new PoolConfig { Name = "ExistingV2Pool" };
			IPool dbPool = await CreatePoolAsync(dbPoolConfig, viaConfig: false);

			// TryUpdateAsync updates the V2 entry (V2 was already created by CreatePoolAsync->GetAsync)
			DateTime scaleUpTime = new DateTime(2025, 2, 1, 12, 0, 0, DateTimeKind.Utc);
			dbPool = await dbPool.TryUpdateAsync(new UpdatePoolOptions
			{
				LastScaleUpTime = scaleUpTime,
				LastAgentCount = 100
			}, CancellationToken.None) ?? throw new Exception("Update failed");

			// Now add the same pool to config (shadow pool)
			await UpdateConfigAsync(config =>
			{
				config.Version = (int)ConfigVersion.IncrementalPoolMigration;
				ComputeConfig computeConfig = config.Plugins.GetComputeConfig();
				computeConfig.Pools.Add(new PoolConfig { Id = dbPoolConfig.Id, Name = "ExistingV2Pool" });
			});

			// Act: get the pool — V2 already exists, should NOT be overwritten
			IPool? pool = await PoolCollection.GetAsync(dbPoolConfig.Id);

			// Assert: V2 entry should have the existing state
			Assert.IsNotNull(pool);
			Assert.AreEqual(scaleUpTime, pool.LastScaleUpTime);
			Assert.AreEqual(100, pool.LastAgentCount);
		}

		[TestMethod]
		public async Task ConfigOnlyPool_V3_CreatesEmptyV2Async()
		{
			// Arrange: config-only pool (no V1 doc in DB at all)
			PoolId configOnlyPoolId = new PoolId("configonlypool");
			await UpdateConfigAsync(config =>
			{
				config.Version = (int)ConfigVersion.IncrementalPoolMigration;
				ComputeConfig computeConfig = config.Plugins.GetComputeConfig();
				computeConfig.Pools.Add(new PoolConfig { Id = configOnlyPoolId, Name = "ConfigOnlyPool" });
			});

			// Act: get the pool — should create V2 entry with empty scaling state, no exception
			IPool? pool = await PoolCollection.GetAsync(configOnlyPoolId);

			// Assert
			Assert.IsNotNull(pool);
			Assert.IsNull(pool.LastScaleUpTime);
			Assert.IsNull(pool.LastScaleDownTime);
			Assert.IsNull(pool.LastAgentCount);
		}
	}
}