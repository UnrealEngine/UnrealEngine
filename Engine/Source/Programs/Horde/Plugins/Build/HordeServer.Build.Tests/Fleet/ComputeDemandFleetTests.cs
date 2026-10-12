// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Compute;
using HordeServer.Agents;
using HordeServer.Agents.Fleet;
using HordeServer.Agents.Pools;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;

namespace HordeServer.Tests.Fleet
{
	/// <summary>
	/// The demand strategy as the fleet service runs it: it publishes, and never resizes a pool
	/// </summary>
	[TestClass]
	public class ComputeDemandFleetTests : BuildTestSetup
	{
		readonly FleetManagerSpy _fleetManagerSpy = new();
		readonly FakeAmazonCloudWatch _cloudWatch = new();

		FleetService CreateFleetService()
		{
			ServiceProvider.GetRequiredService<IOptions<ComputeServerConfig>>().Value.FleetManagerV2 = FleetManagerType.AwsReuse;
			IPoolSizeStrategyFactory demandFactory = new ComputeDemandAwsMetricStrategyFactory(ComputeService, _cloudWatch.Get(), Clock, NullLogger<ComputeDemandAwsMetricStrategy>.Instance);
			IEnumerable<IPoolSizeStrategyFactory> factories = new[] { demandFactory }.Concat(ServiceProvider.GetServices<IPoolSizeStrategyFactory>()).ToList();
			// Everything else comes from the container, so this holds whatever else the service takes
			return ActivatorUtilities.CreateInstance<FleetService>(ServiceProvider, new StubFleetManagerFactory(_fleetManagerSpy), factories);
		}

		async Task ScaleAsync(FleetService service, IPool pool)
		{
			PoolWithAgents poolWithAgents = (await service.GetPoolsWithAgentsAsync()).Single(x => x.Pool.Id == pool.Id);
			await service.CalculateSizeAndScaleAsync(poolWithAgents.Pool, poolWithAgents.Agents, CancellationToken.None);
		}

		static PoolConfig Pool(PoolSizeStrategy strategy, int extraAgentCount) => new()
		{
			Name = "uba-pool",
			EnableAutoscaling = true,
			MinAgents = 0,
			NumReserveAgents = 0,
			SizeStrategies = [new PoolSizeStrategyInfo(strategy, null, "{}", extraAgentCount)],
		};

		[TestMethod]
		[DataRow(0)]
		[DataRow(3)]
		[DataRow(-3)]
		public async Task DemandStrategyNeverResizesThePoolAsync(int extraAgentCount)
		{
			await using FleetService service = CreateFleetService();
			IPool pool = await CreatePoolAsync(Pool(PoolSizeStrategy.ComputeDemandAwsMetric, extraAgentCount));
			await CreateAgentAsync(pool);
			await CreateAgentAsync(pool);
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "uba-pool", new() { ["LogicalCores"] = 100 });

			await ScaleAsync(service, pool);

			Assert.AreEqual(8, _cloudWatch.GetMetricData("Horde").Last(x => x.MetricName == "ComputeDesiredAgents").Value, "Published: 100 cores at 85% and 16 per agent");
			Assert.AreEqual(0, _fleetManagerSpy.ExpandPoolAsyncCallCount, "Metrics only, whatever the offset");
			Assert.AreEqual(0, _fleetManagerSpy.ShrinkPoolAsyncCallCount);
		}

		[TestMethod]
		public async Task DemandReportsDoNotChangePoolsWithoutTheDemandStrategyAsync()
		{
			await using FleetService service = CreateFleetService();
			IPool pool = await CreatePoolAsync(Pool(PoolSizeStrategy.NoOp, 3));
			await ComputeService.SetResourceNeedsAsync(new ClusterId("default"), "session1", "uba-pool", new() { ["LogicalCores"] = 100 });

			await ScaleAsync(service, pool);

			Assert.AreEqual(1, _fleetManagerSpy.ExpandPoolAsyncCallCount, "Scaled out by its own strategy, as before");
			Assert.AreEqual(0, _fleetManagerSpy.ShrinkPoolAsyncCallCount);
			Assert.ThrowsExactly<KeyNotFoundException>(() => _cloudWatch.GetMetricData("Horde"), "Nothing published");
		}
	}
}
