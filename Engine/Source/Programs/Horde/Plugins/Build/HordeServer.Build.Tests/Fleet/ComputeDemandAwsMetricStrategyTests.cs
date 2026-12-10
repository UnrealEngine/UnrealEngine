// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Amazon.CloudWatch.Model;
using EpicGames.Horde.Compute;
using HordeServer.Acls;
using HordeServer.Agents;
using HordeServer.Agents.Fleet;
using HordeServer.Agents.Pools;
using HordeServer.Compute;
using HordeServer.Plugins;
using HordeCommon.Rpc.Messages;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;

namespace HordeServer.Tests.Fleet
{
	[TestClass]
	public class ComputeDemandAwsMetricStrategyTests : BuildTestSetup
	{
		readonly FakeAmazonCloudWatch _cloudWatch = new();

		ComputeDemandAwsMetricStrategy CreateStrategy(ComputeDemandAwsMetricSettings settings)
			=> new(ComputeService, _cloudWatch.Get(), settings, Clock, NullLogger.Instance);

		async Task<(IPool, List<IAgent>)> CreatePoolWithAgentsAsync(int numAgents, int coresPerAgent)
		{
			IPool pool = await CreatePoolAsync(new() { Name = "uba-pool", EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0 });
			List<IAgent> agents = new();
			for (int i = 0; i < numAgents; i++)
			{
				IAgent agent = await CreateAgentAsync(pool.Id, status: null);
				RpcAgentCapabilities capabilities = new([$"LogicalCores={coresPerAgent}"]);
				capabilities.Resources.Add("LogicalCores", coresPerAgent);
				agents.Add((await AgentService.CreateSessionAsync(agent, capabilities, null))!);
			}
			return (pool, agents);
		}

		static Dictionary<string, int> Demand(int needed, int active = 0) => new() { ["LogicalCores"] = needed, ["LogicalCoresActive"] = active };

		Dictionary<string, double> Published() => _cloudWatch.GetMetricData("Horde").ToDictionary(x => x.MetricName, x => x.Value);

		[TestMethod]
		public async Task PublishesDemandSeriesAsync()
		{
			(IPool pool, List<IAgent> agents) = await CreatePoolWithAgentsAsync(2, 16);
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "uba-pool", Demand(68, active: 32));

			PoolSizeResult result = await CreateStrategy(new ComputeDemandAwsMetricSettings()).CalculatePoolSizeAsync(pool, agents);

			Dictionary<string, double> published = Published();
			Assert.AreEqual(68, published["ComputeDemandCores"]);
			Assert.AreEqual(68, published["ComputeNeededCores"]);
			Assert.AreEqual(36, published["ComputeQueueDepthCores"]);
			Assert.AreEqual(32, published["ComputeCapacityCores"]);
			Assert.AreEqual(80, published["ComputeDesiredCores"]); // 68 / 0.85
			Assert.AreEqual(0, published["ComputeOldestWaitSeconds"]);
			Assert.AreEqual(5, published["ComputeDesiredAgents"]); // 80 cores at 16 per agent
			Assert.AreEqual(2, published["ComputeCurrentAgents"]);

			foreach (MetricDatum datum in _cloudWatch.GetMetricData("Horde"))
			{
				Assert.AreEqual(1, datum.StorageResolution, "High resolution");
				CollectionAssert.AreEquivalent(new[] { "Pool=uba-pool", "ComputeCluster=default" }, datum.Dimensions.Select(x => $"{x.Name}={x.Value}").ToArray());
			}

			Assert.AreEqual(2, result.CurrentAgentCount);
			Assert.AreEqual(2, result.DesiredAgentCount, "Metrics only: the pool size is never changed");
			Assert.AreEqual(5, result.ProposedAgentCount, "The agent count demand needs");
		}

		[TestMethod]
		public async Task PublishesZeroWhenIdleAsync()
		{
			(IPool pool, List<IAgent> agents) = await CreatePoolWithAgentsAsync(1, 16);

			await CreateStrategy(new ComputeDemandAwsMetricSettings()).CalculatePoolSizeAsync(pool, agents);

			Dictionary<string, double> published = Published();
			Assert.AreEqual(8, published.Count);
			Assert.AreEqual(0, published["ComputeDemandCores"]);
			Assert.AreEqual(0, published["ComputeDesiredCores"]);
			Assert.AreEqual(16, published["ComputeCapacityCores"]);
		}

		[TestMethod]
		public async Task DesiredAgentsUseCoresPerAgentWithoutAgentsAsync()
		{
			IPool pool = await CreatePoolAsync(new() { Name = "uba-pool", EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0 });
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "uba-pool", Demand(100));

			PoolSizeResult result = await CreateStrategy(new ComputeDemandAwsMetricSettings { CoresPerAgent = 32 }).CalculatePoolSizeAsync(pool, []);

			Assert.AreEqual(0, result.DesiredAgentCount);
			Assert.AreEqual(4, result.ProposedAgentCount); // 118 cores at 32 per agent
			Assert.AreEqual(0, Published()["ComputeCurrentAgents"]);
		}

		[TestMethod]
		public async Task DesiredAgentsUseCoresPerAgentWhenAgentsReportNoCoresAsync()
		{
			(IPool pool, List<IAgent> agents) = await CreatePoolWithAgentsAsync(2, 0);
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "uba-pool", Demand(100));

			PoolSizeResult result = await CreateStrategy(new ComputeDemandAwsMetricSettings { CoresPerAgent = 32 }).CalculatePoolSizeAsync(pool, agents);

			Assert.AreEqual(4, result.ProposedAgentCount); // 118 cores at 32 per agent, not divided by the agents' zero average
		}

		[TestMethod]
		public async Task AgentsReportingNoCoresDoNotLowerTheAverageAsync()
		{
			IPool pool = await CreatePoolAsync(new() { Name = "uba-pool", EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0 });
			List<IAgent> agents = new();
			foreach (int cores in new[] { 16, 0 })
			{
				IAgent agent = await CreateAgentAsync(pool.Id, status: null);
				RpcAgentCapabilities capabilities = new([$"LogicalCores={cores}"]);
				capabilities.Resources.Add("LogicalCores", cores);
				agents.Add((await AgentService.CreateSessionAsync(agent, capabilities, null))!);
			}
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "uba-pool", Demand(68));

			PoolSizeResult result = await CreateStrategy(new ComputeDemandAwsMetricSettings()).CalculatePoolSizeAsync(pool, agents);

			Assert.AreEqual(5, result.ProposedAgentCount, "80 cores at 16 per agent, not at the 8 an average over both agents gives");
		}

		[TestMethod]
		public async Task InvalidTargetUtilizationFallsBackToTheDefaultAsync()
		{
			(IPool pool, List<IAgent> agents) = await CreatePoolWithAgentsAsync(2, 16);
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "uba-pool", Demand(68));

			foreach (double target in new[] { Double.NaN, 0, -1, Double.PositiveInfinity })
			{
				PoolSizeResult result = await CreateStrategy(new ComputeDemandAwsMetricSettings { TargetUtilization = target }).CalculatePoolSizeAsync(pool, agents);
				Assert.AreEqual(5, result.ProposedAgentCount, $"TargetUtilization {target}");
			}
			Assert.IsTrue(_cloudWatch.GetMetricData("Horde").All(x => Double.IsFinite(x.Value)), "CloudWatch rejects NaN");

			// In range after clamping: 68 cores at 100% is 68, at 1% is 6800
			Assert.AreEqual(5, (await CreateStrategy(new ComputeDemandAwsMetricSettings { TargetUtilization = 2 }).CalculatePoolSizeAsync(pool, agents)).ProposedAgentCount);
			Assert.AreEqual(425, (await CreateStrategy(new ComputeDemandAwsMetricSettings { TargetUtilization = 0.001 }).CalculatePoolSizeAsync(pool, agents)).ProposedAgentCount);
		}

		sealed class OtherProposingStrategy : IPoolSizeStrategy
		{
			public string Name => "Other";
			public Task<PoolSizeResult> CalculatePoolSizeAsync(IPoolConfig pool, List<IAgent> agents, CancellationToken cancellationToken = default)
				=> Task.FromResult(new PoolSizeResult(agents.Count, agents.Count, new Dictionary<string, object> { ["Suggested"] = 4 }) { ProposedAgentCount = 4 });
		}

		[TestMethod]
		public async Task OffsetLeavesAnotherStrategysStatusAloneAsync()
		{
			(IPool pool, List<IAgent> agents) = await CreatePoolWithAgentsAsync(2, 16);
			PoolSizeResult result = await new ExtraAgentCountStrategy(new OtherProposingStrategy(), 2).CalculatePoolSizeAsync(pool, agents, CancellationToken.None);

			Assert.AreEqual(6, result.ProposedAgentCount);
			CollectionAssert.AreEquivalent(new[] { "Suggested" }, result.Status!.Keys.ToArray(), "No entry it never defined");
		}

		// The fake has no entry for a namespace nothing was sent to
		static int PublishedCount(FakeAmazonCloudWatch cloudWatch)
		{
			try
			{
				return cloudWatch.GetMetricData("Horde").Count;
			}
			catch (KeyNotFoundException)
			{
				return 0;
			}
		}

		[TestMethod]
		public async Task MetricsCanBeKeptFromCloudWatchAsync()
		{
			(IPool pool, List<IAgent> agents) = await CreatePoolWithAgentsAsync(2, 16);
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "uba-pool", Demand(68));

			PoolSizeResult result = await CreateStrategy(new ComputeDemandAwsMetricSettings { PublishMetrics = false }).CalculatePoolSizeAsync(pool, agents);

			Assert.AreEqual(5, result.ProposedAgentCount, "Still proposes");
			Assert.AreEqual(0, PublishedCount(_cloudWatch), "But sends nothing");
		}

		[TestMethod]
		public async Task ProposalIsInStatusAndNeverNegativeAsync()
		{
			(IPool pool, List<IAgent> agents) = await CreatePoolWithAgentsAsync(2, 16);
			PoolSizeResult plain = await CreateStrategy(new ComputeDemandAwsMetricSettings()).CalculatePoolSizeAsync(pool, agents);
			Assert.AreEqual(0, plain.Status![ComputeDemandAwsMetricStrategy.ProposedAgentsStatusKey]);

			PoolSizeResult offset = await new ExtraAgentCountStrategy(CreateStrategy(new ComputeDemandAwsMetricSettings()), -3).CalculatePoolSizeAsync(pool, agents, CancellationToken.None);
			Assert.AreEqual(0, offset.ProposedAgentCount, "An idle pool with a negative offset proposes no agents, not -3");
			Assert.AreEqual(0, offset.Status![ComputeDemandAwsMetricStrategy.ProposedAgentsStatusKey], "Status carries the offset proposal");
		}

		[TestMethod]
		public async Task DesiredCountsBeyondInt32DoNotOverflowAsync()
		{
			ComputeConfig computeConfig = ServiceProvider.GetRequiredService<IOptionsMonitor<ComputeConfig>>().CurrentValue;
			computeConfig.Clusters = [new ComputeClusterConfig { Id = new ClusterId("default"), MaxDemandPerSession = null }];
			computeConfig.PostLoad(new PluginConfigOptions(ConfigVersion.Latest, Enumerable.Empty<IPluginConfig>(), new AclConfig()));

			IPool pool = await CreatePoolAsync(new() { Name = "uba-pool", EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0 });
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "uba-pool", Demand(Int32.MaxValue));

			PoolSizeResult result = await CreateStrategy(new ComputeDemandAwsMetricSettings { TargetUtilization = 0.5, CoresPerAgent = 1 }).CalculatePoolSizeAsync(pool, []);

			Dictionary<string, double> published = Published();
			Assert.AreEqual(2.0 * Int32.MaxValue, published["ComputeDesiredCores"]);
			Assert.AreEqual(2.0 * Int32.MaxValue, published["ComputeDesiredAgents"]);
			Assert.AreEqual(Int32.MaxValue, result.ProposedAgentCount, "Clamped, not wrapped negative");
		}

		[TestMethod]
		public async Task PublishesDecayedDemandAsync()
		{
			(IPool pool, List<IAgent> agents) = await CreatePoolWithAgentsAsync(1, 16);
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "uba-pool", Demand(100));
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "uba-pool", Demand(10, active: 10));

			await CreateStrategy(new ComputeDemandAwsMetricSettings()).CalculatePoolSizeAsync(pool, agents);

			Assert.AreEqual(100, Published()["ComputeDemandCores"]);
			Assert.AreEqual(10, Published()["ComputeNeededCores"]);
		}

		[TestMethod]
		public async Task ReadsDemandFromConfiguredPoolAsync()
		{
			(IPool pool, List<IAgent> agents) = await CreatePoolWithAgentsAsync(1, 16);
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "", Demand(24));
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session2", "uba-pool", Demand(8));

			await CreateStrategy(new ComputeDemandAwsMetricSettings { DemandPool = "" }).CalculatePoolSizeAsync(pool, agents);

			Assert.AreEqual(24, Published()["ComputeDemandCores"]);
		}

		[TestMethod]
		[DataRow(3)]
		[DataRow(-3)]
		public async Task ExtraAgentCountOffsetsOnlyTheProposalAsync(int extraAgentCount)
		{
			(IPool pool, List<IAgent> agents) = await CreatePoolWithAgentsAsync(2, 16);
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "uba-pool", Demand(68, active: 32));

			IPoolSizeStrategy strategy = new ExtraAgentCountStrategy(CreateStrategy(new ComputeDemandAwsMetricSettings()), extraAgentCount);
			PoolSizeResult result = await strategy.CalculatePoolSizeAsync(pool, agents);

			Assert.AreEqual(2, result.DesiredAgentCount, "Metrics only: the offset never resizes the pool");
			Assert.AreEqual(5 + extraAgentCount, result.ProposedAgentCount);
		}

		[TestMethod]
		public async Task ExtraAgentCountStillResizesOtherStrategiesAsync()
		{
			(IPool pool, List<IAgent> agents) = await CreatePoolWithAgentsAsync(2, 16);
			PoolSizeResult result = await new ExtraAgentCountStrategy(new NoOpPoolSizeStrategy(), -1).CalculatePoolSizeAsync(pool, agents, CancellationToken.None);
			Assert.AreEqual(1, result.DesiredAgentCount);
			Assert.IsNull(result.ProposedAgentCount);
		}

		[TestMethod]
		public async Task CreatedFromPoolConfigAsync()
		{
			IPoolSizeStrategyFactory factory = ServiceProvider.GetServices<IPoolSizeStrategyFactory>().Single(x => x.Type == PoolSizeStrategy.ComputeDemandAwsMetric);
			IPoolSizeStrategy strategy = factory.Create(System.Text.Json.Nodes.JsonNode.Parse("{ \"computeClusterId\": \"farm\", \"targetUtilization\": 0.5 }")!.AsObject());

			ComputeDemandAwsMetricSettings settings = ((ComputeDemandAwsMetricStrategy)strategy).Settings;
			Assert.AreEqual("farm", settings.ComputeClusterId);
			Assert.AreEqual(0.5, settings.TargetUtilization);
		}
	}
}
