// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

extern alias HordeAgent;
using System.Text.Json;
using System.Text.Json.Nodes;
using EpicGames.Horde.Common;
using HordeServer.Agents;
using HordeServer.Agents.Fleet;
using HordeServer.Agents.Fleet.Providers;
using HordeServer.Agents.Pools;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;

#pragma warning disable CS0618 // Type or member is obsolete

namespace HordeServer.Tests.Fleet
{
	public class FleetManagerSpy : IFleetManager
	{
		// Pools are scaled in parallel, so the counts and lists are updated under a lock
		public int ExpandPoolAsyncCallCount
		{
			get
			{
				lock (_lock)
				{
					return _expandCount;
				}
			}
		}
		public int ShrinkPoolAsyncCallCount
		{
			get
			{
				lock (_lock)
				{
					return _shrinkCount;
				}
			}
		}
		private readonly object _lock = new();
		private int _expandCount;
		private int _shrinkCount;
		public IReadOnlyList<IAgent> ExpandAgents => _expandAgents;
		public IReadOnlyList<IAgent> ShrinkAgents => _shrinkAgents;

		private readonly List<IAgent> _expandAgents = new();
		private readonly List<IAgent> _shrinkAgents = new();

		public Task<ScaleResult> ExpandPoolAsync(IPool pool, IReadOnlyList<IAgent> agents, int count, CancellationToken cancellationToken)
		{
			lock (_lock)
			{
				_expandCount++;
				_expandAgents.AddRange(agents);
			}
			return Task.FromResult(new ScaleResult(FleetManagerOutcome.Success, count, 0));
		}

		public Task<ScaleResult> ShrinkPoolAsync(IPool pool, IReadOnlyList<IAgent> agents, int count, CancellationToken cancellationToken)
		{
			lock (_lock)
			{
				_shrinkCount++;
				_shrinkAgents.AddRange(agents);
			}
			return Task.FromResult(new ScaleResult(FleetManagerOutcome.Success, 0, count));
		}

		public Task<int> GetNumStoppedInstancesAsync(IPoolConfig pool, CancellationToken cancellationToken)
		{
			throw new NotImplementedException();
		}
	}

	public class FakeFleetManager : IFleetManager
	{
		public const string ScaleOutMessage = "Pool scaled out by fake fleet manager";
		public const string ScaleInMessage = "Pool scaled in by fake fleet manager";

		public int AgentsAddedCount { get; private set; }
		public int AgentsRemovedCount { get; private set; }

		public ScaleResult? ForceResult { get; set; } = null;

		public Task<ScaleResult> ExpandPoolAsync(IPool pool, IReadOnlyList<IAgent> agents, int count, CancellationToken cancellationToken = default)
		{
			AgentsAddedCount += count;
			ScaleResult scaleResult = new(FleetManagerOutcome.Success, count, 0, ScaleOutMessage);
			return Task.FromResult(ForceResult ?? scaleResult);
		}

		public Task<ScaleResult> ShrinkPoolAsync(IPool pool, IReadOnlyList<IAgent> agents, int count, CancellationToken cancellationToken = default)
		{
			AgentsRemovedCount += count;
			ScaleResult scaleResult = new(FleetManagerOutcome.Success, 0, count, ScaleInMessage);
			return Task.FromResult(ForceResult ?? scaleResult);
		}

		public Task<int> GetNumStoppedInstancesAsync(IPoolConfig pool, CancellationToken cancellationToken = default)
		{
			throw new NotImplementedException();
		}
	}

	public class StubFleetManagerFactory : IFleetManagerFactory
	{
		private readonly IFleetManager _fleetManager;

		public StubFleetManagerFactory(IFleetManager fleetManager)
		{
			_fleetManager = fleetManager;
		}

		public IFleetManager CreateFleetManager(FleetManagerType type, JsonObject? config = null)
		{
			return _fleetManager;
		}
	}

	[TestClass]
	public class FleetServiceTest : BuildTestSetup
	{
		readonly FleetManagerSpy _fleetManagerSpy = new();
		ShadowPoolSizeService _shadows = null!; // Hooked into the fleet service by GetFleetService

		[TestInitialize]
		public async Task UpdateConfigAsync()
		{
			await UpdateConfigAsync(x => x.Plugins.GetComputeConfig().Pools.Clear());
		}

		public override async ValueTask DisposeAsync()
		{
			_shadows?.Dispose();
			await base.DisposeAsync();
			GC.SuppressFinalize(this);
		}

		[TestMethod]
		public void ShadowStrategiesAreHookedIntoTheFleetService()
		{
			IPoolSizeObserver observer = ServiceProvider.GetServices<IPoolSizeObserver>().Single();
			Assert.AreSame(ServiceProvider.GetRequiredService<ShadowPoolSizeService>(), observer);
			Assert.IsNotNull(FleetService);
		}

		[TestMethod]
		public async Task OnlyEnabledAgentsAreAutoScaledAsync()
		{
			await using FleetService service = GetFleetService(_fleetManagerSpy);
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = "testPool", EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0, SizeStrategy = PoolSizeStrategy.LeaseUtilization });
			await CreateAgentAsync(pool, true);
			await CreateAgentAsync(pool, true);
			await CreateAgentAsync(pool, false);

			PoolWithAgents poolWithAgents = (await service.GetPoolsWithAgentsAsync())[0];
			await service.ScalePoolAsync(pool, poolWithAgents.Agents, new PoolSizeResult(2, 5), CancellationToken.None);
			Assert.AreEqual(2, _fleetManagerSpy.ExpandAgents.Count);
			Assert.IsTrue(_fleetManagerSpy.ExpandAgents[0].Enabled);
			Assert.IsTrue(_fleetManagerSpy.ExpandAgents[1].Enabled);
		}

		[TestMethod]
		public async Task ScaleOutWithPendingShutdownsAsync()
		{
			await using FleetService service = GetFleetService(new FakeFleetManager());
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = "testPool", EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0, SizeStrategy = PoolSizeStrategy.LeaseUtilization });
			IAgent agent1 = await CreateAgentAsync(pool, true);
			IAgent agent2 = await CreateAgentAsync(pool, true, requestShutdown: true);

			PoolWithAgents poolWithAgents = (await service.GetPoolsWithAgentsAsync())[0];
			Assert.AreEqual(1, poolWithAgents.Agents.Count);
			ScaleResult result = await service.ScalePoolAsync(pool, poolWithAgents.Agents, new PoolSizeResult(poolWithAgents.Agents.Count, 2), CancellationToken.None);
			//			Assert.AreEqual(FleetManagerOutcome.Success, result.Outcome);
			Assert.AreEqual("Scaled out by only cancelling shutdowns", result.Message);
			Assert.AreEqual(1, result.AgentsAddedCount);

			Assert.IsFalse((await AgentService.GetAgentAsync(agent2.Id))!.RequestShutdown);
		}

		[TestMethod]
		public async Task ScaleOutWithPendingShutdownsWithStoppedAgentsAsync()
		{
			await using FleetService service = GetFleetService(new FakeFleetManager());
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = "testPool", EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0, SizeStrategy = PoolSizeStrategy.LeaseUtilization });
			IAgent agent1 = await CreateAgentAsync(pool, true);
			IAgent agent2 = await CreateAgentAsync(pool, false);
			IAgent agent3 = await CreateAgentAsync(pool, true, requestShutdown: true);

			PoolWithAgents poolWithAgents = (await service.GetPoolsWithAgentsAsync())[0];
			Assert.AreEqual(1, poolWithAgents.Agents.Count);
			ScaleResult result = await service.ScalePoolAsync(pool, poolWithAgents.Agents, new PoolSizeResult(poolWithAgents.Agents.Count, 3), CancellationToken.None);
			Assert.AreEqual(FleetManagerOutcome.Success, result.Outcome);
			Assert.AreEqual(FakeFleetManager.ScaleOutMessage, result.Message);
			Assert.AreEqual(2, result.AgentsAddedCount);

			Assert.IsFalse((await AgentService.GetAgentAsync(agent3.Id))!.RequestShutdown);
		}

		[TestMethod]
		public async Task ScaleOutCooldownAsync()
		{
			await using FleetService service = GetFleetService(_fleetManagerSpy);
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = "testPool", EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0, SizeStrategy = PoolSizeStrategy.NoOp });

			// First scale-out will succeed
			ScaleResult result = await service.ScalePoolAsync(pool, new List<IAgent>(), new PoolSizeResult(0, 1), CancellationToken.None);
			Assert.AreEqual(new ScaleResult(FleetManagerOutcome.Success, 1, 0), result);
			Assert.AreEqual(1, _fleetManagerSpy.ExpandPoolAsyncCallCount);

			// Cannot scale-out due to cool-down
			result = await service.ScalePoolAsync(pool, new List<IAgent>(), new PoolSizeResult(0, 2), CancellationToken.None);
			Assert.AreEqual(new ScaleResult(FleetManagerOutcome.NoOp, 0, 0), result);
			Assert.AreEqual(1, _fleetManagerSpy.ExpandPoolAsyncCallCount);

			// Wait some time and then try again
			await Clock.AdvanceAsync(TimeSpan.FromHours(2));
			result = await service.ScalePoolAsync(pool, new List<IAgent>(), new PoolSizeResult(0, 2), CancellationToken.None);
			Assert.AreEqual(new ScaleResult(FleetManagerOutcome.Success, 2, 0), result);
			Assert.AreEqual(2, _fleetManagerSpy.ExpandPoolAsyncCallCount);
		}

		[TestMethod]
		public async Task ScaleInCooldownAsync()
		{
			await using FleetService service = GetFleetService(_fleetManagerSpy);
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = "testPool", EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0, SizeStrategy = PoolSizeStrategy.NoOp });
			IAgent agent1 = await CreateAgentAsync(pool);
			IAgent agent2 = await CreateAgentAsync(pool);

			// First scale-in will succeed
			ScaleResult result = await service.ScalePoolAsync(pool, new List<IAgent> { agent1, agent2 }, new PoolSizeResult(2, 1), CancellationToken.None);
			Assert.AreEqual(new ScaleResult(FleetManagerOutcome.Success, 0, 1), result);
			Assert.AreEqual(1, _fleetManagerSpy.ShrinkPoolAsyncCallCount);

			// Cannot scale-in due to cool-down
			result = await service.ScalePoolAsync(pool, new List<IAgent> { agent1 }, new PoolSizeResult(1, 0), CancellationToken.None);
			Assert.AreEqual(new ScaleResult(FleetManagerOutcome.NoOp, 0, 0), result);
			Assert.AreEqual(1, _fleetManagerSpy.ShrinkPoolAsyncCallCount);

			// Wait some time and then try again
			await Clock.AdvanceAsync(TimeSpan.FromHours(2));
			result = await service.ScalePoolAsync(pool, new List<IAgent> { agent1 }, new PoolSizeResult(1, 0), CancellationToken.None);
			Assert.AreEqual(new ScaleResult(FleetManagerOutcome.Success, 0, 1), result);
			Assert.AreEqual(2, _fleetManagerSpy.ShrinkPoolAsyncCallCount);
		}

		[TestMethod]
		public async Task ScaleOutDuringDowntimeAsync()
		{
			await using FleetService service = GetFleetService(_fleetManagerSpy, true);
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = "testPool", EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0, SizeStrategy = PoolSizeStrategy.NoOp });
			ScaleResult result = await service.ScalePoolAsync(pool, new List<IAgent>(), new PoolSizeResult(0, 1), CancellationToken.None);
			Assert.AreEqual(new ScaleResult(FleetManagerOutcome.NoOp, 0, 0), result);
			Assert.AreEqual(0, _fleetManagerSpy.ExpandPoolAsyncCallCount);
		}

		[TestMethod]
		public async Task ScaleInDuringDowntimeAsync()
		{
			await using FleetService service = GetFleetService(_fleetManagerSpy, true);
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = "testPool", EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0, SizeStrategy = PoolSizeStrategy.NoOp });
			IAgent agent1 = await CreateAgentAsync(pool);
			IAgent agent2 = await CreateAgentAsync(pool);

			await service.ScalePoolAsync(pool, new List<IAgent> { agent1, agent2 }, new PoolSizeResult(2, 1), CancellationToken.None);
			Assert.AreEqual(1, _fleetManagerSpy.ShrinkPoolAsyncCallCount);
		}

		static PoolConfig ShadowPool(int extraAgentCount = 0, List<PoolSizeStrategyInfo>? shadows = null, string name = "uba-pool") => new()
		{
			Name = name,
			EnableAutoscaling = true,
			MinAgents = 0,
			NumReserveAgents = 0,
			SizeStrategies = [new PoolSizeStrategyInfo(PoolSizeStrategy.NoOp, null, "{}", extraAgentCount)],
			ShadowSizeStrategies = shadows,
		};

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
		public async Task ShadowStrategiesAreRecordedButNeverAppliedAsync()
		{
			FakeAmazonCloudWatch cloudWatch = new();
			IPoolSizeStrategyFactory demandFactory = new ComputeDemandAwsMetricStrategyFactory(ComputeService, cloudWatch.Get(), Clock, NullLogger<ComputeDemandAwsMetricStrategy>.Instance);
			await using FleetService service = GetFleetService(_fleetManagerSpy, extraFactories: [demandFactory]);

			IPool pool = await CreatePoolAsync(ShadowPool(shadows:
			[
				new PoolSizeStrategyInfo(PoolSizeStrategy.ComputeQueueAwsMetric, null, "{}"), // Publishes for AWS policies with no switch to stop it, so refused
				new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, Condition.Parse("timeUtcHour ~= '('"), "{}"), // Parses, but throws when evaluated
				new PoolSizeStrategyInfo(PoolSizeStrategy.ComputeDemandAwsMetric, null, "{}"),
				new PoolSizeStrategyInfo(PoolSizeStrategy.ComputeDemandAwsMetric, null, "{\"publishMetrics\": false}"),
			]));
			await CreateAgentAsync(pool);
			await CreateAgentAsync(pool);
			await ComputeService.SetResourceNeedsAsync(new EpicGames.Horde.Compute.ClusterId("default"), "session1", "uba-pool", new() { ["LogicalCores"] = 100 });

			await service.TickLeaderAsync(CancellationToken.None);

			ShadowPoolSizeService.PoolSizeSnapshot snapshot = _shadows.PoolSizes[pool.Id];
			Assert.AreEqual(2, snapshot.CurrentAgents);
			CollectionAssert.AreEqual(new[] { new ShadowPoolSizeService.StrategySize("NoOp", false, 2), new ShadowPoolSizeService.StrategySize("ComputeDemandAwsMetric[2]", true, 8), new ShadowPoolSizeService.StrategySize("ComputeDemandAwsMetric[3]", true, 8) }, snapshot.Strategies.ToArray(),
				"Broken shadows are skipped; demand proposes 8 agents (100 cores at 85% and 16 cores per agent)");
			Assert.AreEqual(8, PublishedCount(cloudWatch), "Only the demand shadow without publishMetrics false sends its 8 series");
			Assert.AreEqual(0, _fleetManagerSpy.ExpandPoolAsyncCallCount, "Only the pool's own strategy sizes the pool");
			Assert.AreEqual(0, _fleetManagerSpy.ShrinkPoolAsyncCallCount);
		}

		[TestMethod]
		public async Task PoolIsScaledBeforeShadowStrategiesRunAsync()
		{
			int expandCallsSeenByShadow = -1;
			IPoolSizeStrategyFactory shadowFactory = new StubStrategyFactory(PoolSizeStrategy.JobQueue, () => expandCallsSeenByShadow = _fleetManagerSpy.ExpandPoolAsyncCallCount);
			await using FleetService service = GetFleetService(_fleetManagerSpy, extraFactories: [shadowFactory]);
			await CreatePoolAsync(ShadowPool(extraAgentCount: 3, shadows: [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}")]));

			await service.TickLeaderAsync(CancellationToken.None);

			Assert.AreEqual(1, _fleetManagerSpy.ExpandPoolAsyncCallCount);
			Assert.AreEqual(1, expandCallsSeenByShadow, "The pool had already been scaled when the shadow ran");
		}

		[TestMethod]
		public async Task PoolWithoutShadowStrategiesScalesAsBeforeAsync()
		{
			await using FleetService service = GetFleetService(_fleetManagerSpy);
			IPool pool = await CreatePoolAsync(ShadowPool(extraAgentCount: 3));

			await service.TickLeaderAsync(CancellationToken.None);

			Assert.AreEqual(1, _fleetManagerSpy.ExpandPoolAsyncCallCount);
			Assert.AreEqual(0, _fleetManagerSpy.ShrinkPoolAsyncCallCount);
			Assert.AreEqual(3, _shadows.PoolSizes[pool.Id].Strategies.Single(x => !x.Shadow).DesiredAgents);
			Assert.IsFalse(_shadows.PoolSizes[pool.Id].Strategies.Any(x => x.Shadow));
		}

		[TestMethod]
		public async Task ShadowsRunForAPoolWithAutoscalingOffAsync()
		{
			await using FleetService service = GetFleetService(_fleetManagerSpy, extraFactories: [new StubStrategyFactory(PoolSizeStrategy.JobQueue, () => 5)]);
			PoolConfig config = ShadowPool(extraAgentCount: 3, shadows: [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}")]);
			config.EnableAutoscaling = false; // Trialling a strategy on a pool before letting it scale
			IPool pool = await CreatePoolAsync(config);

			await service.TickLeaderAsync(CancellationToken.None);

			Assert.AreEqual(0, _fleetManagerSpy.ExpandPoolAsyncCallCount, "Not scaled");
			CollectionAssert.AreEqual(new[] { new ShadowPoolSizeService.StrategySize("NoOp", false, 3), new ShadowPoolSizeService.StrategySize("Stub[0]", true, 5) }, _shadows.PoolSizes[pool.Id].Strategies.ToArray());
		}

		[TestMethod]
		public async Task ShadowsRunForAPoolWhoseScalingThrowsAsync()
		{
			await using FleetService service = GetFleetService(_fleetManagerSpy, extraFactories: [new StubStrategyFactory(PoolSizeStrategy.JobQueue, () => 5)], fleetManagerFactory: new ThrowingFleetManagerFactory());
			IPool pool = await CreatePoolAsync(ShadowPool(extraAgentCount: 3, shadows: [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}")]));

			await service.TickLeaderAsync(CancellationToken.None);

			CollectionAssert.AreEqual(new[] { new ShadowPoolSizeService.StrategySize("NoOp", false, 3), new ShadowPoolSizeService.StrategySize("Stub[0]", true, 5) }, _shadows.PoolSizes[pool.Id].Strategies.ToArray());
		}

		class ThrowingFleetManagerFactory : IFleetManagerFactory
		{
			public IFleetManager CreateFleetManager(FleetManagerType type, JsonObject? config = null) => throw new ArgumentException("Bad fleet manager config");
		}

		[TestMethod]
		public async Task ChangedStrategiesLeaveNoStaleSizesAsync()
		{
			IPoolSizeStrategyFactory shadowFactory = new StubStrategyFactory(PoolSizeStrategy.JobQueue, () => 0);
			await using FleetService service = GetFleetService(_fleetManagerSpy, extraFactories: [shadowFactory]);
			IPool pool = await CreatePoolAsync(ShadowPool(shadows: [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}")]));

			await service.TickLeaderAsync(CancellationToken.None);
			Assert.AreEqual(2, _shadows.PoolSizes[pool.Id].Strategies.Count);

			// Remove the shadow and switch the pool's own strategy
			await UpdateConfigAsync(x =>
			{
				PoolConfig config = x.Plugins.GetComputeConfig().Pools.Single(p => p.Name == "uba-pool");
				config.ShadowSizeStrategies = null;
				config.SizeStrategies = [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}")];
			});
			await service.TickLeaderAsync(CancellationToken.None);

			CollectionAssert.AreEqual(new[] { new ShadowPoolSizeService.StrategySize("Stub", false, 0) }, _shadows.PoolSizes[pool.Id].Strategies.ToArray());
		}

		[TestMethod]
		public async Task PoolsNoLongerConfiguredStopReportingAsync()
		{
			await using FleetService service = GetFleetService(_fleetManagerSpy);
			IPool pool = await CreatePoolAsync(ShadowPool());

			await service.TickLeaderAsync(CancellationToken.None);
			Assert.IsTrue(_shadows.PoolSizes.ContainsKey(pool.Id));

			await UpdateConfigAsync(x => x.Plugins.GetComputeConfig().Pools.Clear());
			await service.TickLeaderAsync(CancellationToken.None);
			Assert.IsFalse(_shadows.PoolSizes.ContainsKey(pool.Id));
		}

		[TestMethod]
		public async Task EveryPoolIsScaledBeforeAnyShadowRunsAsync()
		{
			List<int> expandCallsSeenByShadows = new();
			IPoolSizeStrategyFactory shadowFactory = new StubStrategyFactory(PoolSizeStrategy.JobQueue, () =>
			{
				lock (expandCallsSeenByShadows)
				{
					expandCallsSeenByShadows.Add(_fleetManagerSpy.ExpandPoolAsyncCallCount);
				}
				return 0;
			});
			await using FleetService service = GetFleetService(_fleetManagerSpy, extraFactories: [shadowFactory]);
			List<PoolSizeStrategyInfo> shadows = [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}")];
			IPool pool1 = await CreatePoolAsync(ShadowPool(extraAgentCount: 3, shadows: shadows, name: "pool-1"));
			IPool pool2 = await CreatePoolAsync(ShadowPool(extraAgentCount: 3, shadows: shadows, name: "pool-2"));

			await service.TickLeaderAsync(CancellationToken.None);

			CollectionAssert.AreEqual(new[] { 2, 2 }, expandCallsSeenByShadows, "Both pools were scaled before either shadow ran");
			foreach (IPool pool in new[] { pool1, pool2 })
			{
				CollectionAssert.AreEqual(new[] { new ShadowPoolSizeService.StrategySize("NoOp", false, 3), new ShadowPoolSizeService.StrategySize("Stub[0]", true, 0) }, _shadows.PoolSizes[pool.Id].Strategies.ToArray());
			}
		}

		[TestMethod]
		public async Task SlowShadowIsLeftBehindAtTheDeadlineAsync()
		{
			BlockingStrategy shadow = new();
			await using FleetService service = GetFleetService(_fleetManagerSpy, extraFactories: [new BlockingStrategyFactory(PoolSizeStrategy.JobQueue, shadow)]);
			TaskCompletionSource deadline = new(TaskCreationOptions.RunContinuationsAsynchronously);
			_shadows.WaitForShadowDeadlineAsync = _ => deadline.Task; // The test says when the deadline passes
			IPool pool = await CreatePoolAsync(ShadowPool(extraAgentCount: 3, shadows: [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}")]));

			// The shadow ignores cancellation, so only no longer waiting for it lets the tick finish
			long generation;
			try
			{
				ValueTask tick = service.TickLeaderAsync(CancellationToken.None);
				await shadow.Started.Task.WaitAsync(TimeSpan.FromSeconds(30));
				deadline.SetResult();
				await tick.AsTask().WaitAsync(TimeSpan.FromSeconds(30));
				Assert.AreEqual(1, _fleetManagerSpy.ExpandPoolAsyncCallCount, "The pool was still scaled");
				await shadow.Cancelled.Task.WaitAsync(TimeSpan.FromSeconds(30)); // Cancelled at the deadline, off the tick
				CollectionAssert.AreEqual(new[] { new ShadowPoolSizeService.StrategySize("NoOp", false, 3) }, _shadows.PoolSizes[pool.Id].Strategies.ToArray());

				// The next tick sizes the pool but starts no second pass while the first is still running
				await service.TickLeaderAsync(CancellationToken.None).AsTask().WaitAsync(TimeSpan.FromSeconds(30));
				Assert.AreEqual(1, shadow.Starts, "No new shadow pass while the abandoned one runs");
				generation = _shadows.PoolSizes[pool.Id].Generation;
			}
			finally
			{
				// The abandoned pass finishes late; its result belongs to an older snapshot and is dropped. Also on failure, so no pass outlives the test.
				shadow.Release.TrySetResult();
			}
			await _shadows.ShadowPass.WaitAsync(TimeSpan.FromSeconds(30));
			Assert.AreEqual(generation, _shadows.PoolSizes[pool.Id].Generation);
			CollectionAssert.AreEqual(new[] { new ShadowPoolSizeService.StrategySize("NoOp", false, 3) }, _shadows.PoolSizes[pool.Id].Strategies.ToArray(), "No late shadow size on the newer snapshot");

			// Once it has ended, shadows run again; with no deadline this time, the tick waits for them
			_shadows.WaitForShadowDeadlineAsync = _ => new TaskCompletionSource().Task;
			await service.TickLeaderAsync(CancellationToken.None).AsTask().WaitAsync(TimeSpan.FromSeconds(30));
			Assert.AreEqual(2, shadow.Starts);
			CollectionAssert.AreEqual(new[] { new ShadowPoolSizeService.StrategySize("NoOp", false, 3), new ShadowPoolSizeService.StrategySize("Blocking[0]", true, 0) }, _shadows.PoolSizes[pool.Id].Strategies.ToArray());
		}

		[TestMethod]
		public async Task BlockingCancellationCallbackDoesNotHoldTheTickAsync()
		{
			using ManualResetEventSlim callbackGate = new();
			BlockingStrategy shadow = new() { OnCancel = () => callbackGate.Wait() }; // A strategy whose cancellation callback blocks
			await using FleetService service = GetFleetService(_fleetManagerSpy, extraFactories: [new BlockingStrategyFactory(PoolSizeStrategy.JobQueue, shadow)]);
			TaskCompletionSource deadline = new(TaskCreationOptions.RunContinuationsAsynchronously);
			_shadows.WaitForShadowDeadlineAsync = _ => deadline.Task;
			await CreatePoolAsync(ShadowPool(extraAgentCount: 3, shadows: [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}")]));

			try
			{
				ValueTask tick = service.TickLeaderAsync(CancellationToken.None);
				await shadow.Started.Task.WaitAsync(TimeSpan.FromSeconds(30));
				deadline.SetResult();
				await tick.AsTask().WaitAsync(TimeSpan.FromSeconds(30));
				await shadow.Cancelled.Task.WaitAsync(TimeSpan.FromSeconds(30)); // The callback ran, and is still blocked, while the tick had already returned
				Assert.IsFalse(callbackGate.IsSet);
			}
			finally
			{
				// Also on failure, so no thread stays blocked in the callback and no pass outlives the test
				callbackGate.Set();
				shadow.Release.TrySetResult();
			}
			await _shadows.ShadowPass.WaitAsync(TimeSpan.FromSeconds(30));
		}

		[TestMethod]
		public async Task BlockingCancellationCallbackDoesNotHoldShutdownAsync()
		{
			using ManualResetEventSlim callbackGate = new();
			BlockingStrategy shadow = new() { OnCancel = () => callbackGate.Wait() };
			await using FleetService service = GetFleetService(_fleetManagerSpy, extraFactories: [new BlockingStrategyFactory(PoolSizeStrategy.JobQueue, shadow)]);
			_shadows.WaitForShadowDeadlineAsync = token => Task.Delay(Timeout.Infinite, token); // Only the tick's cancellation ends the wait
			await CreatePoolAsync(ShadowPool(extraAgentCount: 3, shadows: [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}")]));
			using CancellationTokenSource shutdown = new();

			try
			{
				ValueTask tick = service.TickLeaderAsync(shutdown.Token);
				await shadow.Started.Task.WaitAsync(TimeSpan.FromSeconds(30));
				await Task.Run(() => shutdown.Cancel()).WaitAsync(TimeSpan.FromSeconds(30)); // As the ticker does on shutdown: returns although the callback blocks
				await shadow.Cancelled.Task.WaitAsync(TimeSpan.FromSeconds(30));
				Assert.IsFalse(callbackGate.IsSet);
				try
				{
					await tick.AsTask().WaitAsync(TimeSpan.FromSeconds(30));
				}
				catch (OperationCanceledException)
				{
				}
			}
			finally
			{
				callbackGate.Set();
				shadow.Release.TrySetResult();
			}
			await _shadows.ShadowPass.WaitAsync(TimeSpan.FromSeconds(30));
		}

		[TestMethod]
		public async Task PoolSizesAreExportedThroughTheMeterAsync()
		{
			await using FleetService service = GetFleetService(_fleetManagerSpy, extraFactories: [new StubStrategyFactory(PoolSizeStrategy.JobQueue, () => 5)]);
			IPool pool = await CreatePoolAsync(ShadowPool(extraAgentCount: 3, shadows: [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}")]));
			await service.TickLeaderAsync(CancellationToken.None);

			using MetricRecorder recorder = new(Meter, "horde.fleet.pool.");
			recorder.RecordObservableInstruments();

			// Other fleet services on this meter report the same pool; this one's values are among them
			(string?, string?, double)[] desired = recorder.Get("horde.fleet.pool.desiredAgents").Where(x => x.GetTag("pool") == pool.Id.ToString()).Select(x => (x.GetTag("strategy"), x.GetTag("shadow"), x.Value)).ToArray();
			CollectionAssert.Contains(desired, ("NoOp", "False", 3.0));
			CollectionAssert.Contains(desired, ("Stub[0]", "True", 5.0));
			CollectionAssert.Contains(recorder.Get("horde.fleet.pool.currentAgents").Where(x => x.GetTag("pool") == pool.Id.ToString()).Select(x => x.Value).ToArray(), 0.0);
		}

		[TestMethod]
		public async Task DisposedShadowServiceStopsExportingAsync()
		{
			await using FleetService service = GetFleetService(_fleetManagerSpy);
			IPool pool = await CreatePoolAsync(ShadowPool(extraAgentCount: 3));
			await service.TickLeaderAsync(CancellationToken.None);
			Assert.IsTrue(_shadows.MeasureDesiredAgents().Any(x => x.Tags.ToArray().Contains(new KeyValuePair<string, object?>("pool", pool.Id.ToString()))));

			_shadows.Dispose();

			Assert.AreEqual(0, _shadows.MeasureDesiredAgents().Count(), "Its gauge callbacks stay on the shared meter, but report nothing");
			Assert.AreEqual(0, _shadows.MeasureCurrentAgents().Count());
		}

		[TestMethod]
		public async Task ShadowsOfOneTypeReportApartAsync()
		{
			int calls = 0;
			IPoolSizeStrategyFactory shadowFactory = new StubStrategyFactory(PoolSizeStrategy.JobQueue, () => ++calls * 10);
			await using FleetService service = GetFleetService(_fleetManagerSpy, extraFactories: [shadowFactory]);
			IPool pool = await CreatePoolAsync(ShadowPool(shadows: [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}"), new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}", 5)]));

			await service.TickLeaderAsync(CancellationToken.None);

			CollectionAssert.AreEqual(new[] { "NoOp", "Stub[0]", "Stub[1]" }, _shadows.PoolSizes[pool.Id].Strategies.Select(x => x.Strategy).ToArray());
		}

		[TestMethod]
		public async Task PoolsFromTheCollectionKeepTheirShadowsAsync()
		{
			IPool pool = await CreatePoolAsync(ShadowPool(shadows: [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}")]));
			IPoolConfig fromCollection = (await PoolCollection.GetAsync(pool.Id))!;
			Assert.AreEqual(1, fromCollection.ShadowSizeStrategies?.Count, "The IPool wrapper forwards them like every other setting");
		}

		[TestMethod]
		public async Task HungShadowStopsReportingAsync()
		{
			SecondPassBlocks shadow = new();
			await using FleetService service = GetFleetService(_fleetManagerSpy, extraFactories: [new SingleStrategyFactory(PoolSizeStrategy.JobQueue, shadow)]);
			IPool pool = await CreatePoolAsync(ShadowPool(shadows: [new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{}")]));
			_shadows.WaitForShadowDeadlineAsync = _ => new TaskCompletionSource().Task; // Wait for the first pass to finish
			await service.TickLeaderAsync(CancellationToken.None);
			CollectionAssert.Contains(_shadows.PoolSizes[pool.Id].Strategies.ToArray(), new ShadowPoolSizeService.StrategySize("Gated[0]", true, 7));

			// The next pass hangs past the deadline
			TaskCompletionSource deadline = new(TaskCreationOptions.RunContinuationsAsynchronously);
			_shadows.WaitForShadowDeadlineAsync = _ => deadline.Task;
			ValueTask tick = service.TickLeaderAsync(CancellationToken.None);
			await shadow.SecondStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
			deadline.SetResult();
			await tick.AsTask().WaitAsync(TimeSpan.FromSeconds(30));

			Assert.IsFalse(_shadows.PoolSizes[pool.Id].Strategies.Any(x => x.Shadow), "Its last size is not carried forward as if current");
			shadow.Release.SetResult();
			await _shadows.ShadowPass.WaitAsync(TimeSpan.FromSeconds(30)); // Nothing of the abandoned pass outlives the test
		}

		sealed class SingleStrategyFactory(PoolSizeStrategy type, IPoolSizeStrategy strategy) : IPoolSizeStrategyFactory
		{
			public PoolSizeStrategy Type => type;
			public IPoolSizeStrategy Create(JsonObject config) => strategy;
		}

		// Answers 7 at once the first time; blocks every later pass until released
		sealed class SecondPassBlocks : IPoolSizeStrategy
		{
			int _calls;
			public TaskCompletionSource SecondStarted { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource Release { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public string Name => "Gated";
			public async Task<PoolSizeResult> CalculatePoolSizeAsync(IPoolConfig pool, List<IAgent> agents, CancellationToken cancellationToken = default)
			{
				if (Interlocked.Increment(ref _calls) > 1)
				{
					SecondStarted.TrySetResult();
					await Release.Task.WaitAsync(cancellationToken);
				}
				return new PoolSizeResult(agents.Count, 7);
			}
		}

		[TestMethod]
		public async Task StaleSnapshotsAreNotExportedAsync()
		{
			await using FleetService service = GetFleetService(_fleetManagerSpy);
			await CreatePoolAsync(ShadowPool(extraAgentCount: 3));
			await service.TickLeaderAsync(CancellationToken.None);
			Assert.IsTrue(_shadows.MeasureDesiredAgents().Any());
			Assert.IsTrue(_shadows.MeasureCurrentAgents().Any());

			// This server stops winning the fleet tick, so its snapshot is never refreshed
			await Clock.AdvanceAsync(TimeSpan.FromMinutes(3));
			Assert.IsFalse(_shadows.MeasureDesiredAgents().Any(), "Stale sizes are not reported as current");
			Assert.IsFalse(_shadows.MeasureCurrentAgents().Any());
		}

		sealed class BlockingStrategyFactory(PoolSizeStrategy type, BlockingStrategy strategy) : IPoolSizeStrategyFactory
		{
			public PoolSizeStrategy Type => type;
			public IPoolSizeStrategy Create(JsonObject config) => strategy;
		}

		// A shadow that runs until released and ignores cancellation, as a strategy blocked on Redis or Mongo would
		sealed class BlockingStrategy : IPoolSizeStrategy
		{
			public TaskCompletionSource Started { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource Release { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public int Starts { get; private set; }
			public TaskCompletionSource Cancelled { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
			public Action? OnCancel { get; init; }
			public string Name => "Blocking";
			public async Task<PoolSizeResult> CalculatePoolSizeAsync(IPoolConfig pool, List<IAgent> agents, CancellationToken cancellationToken = default)
			{
				Starts++;
				using CancellationTokenRegistration registration = cancellationToken.Register(() =>
				{
					Cancelled.TrySetResult();
					OnCancel?.Invoke();
				});
				Started.TrySetResult();
				await Release.Task;
				return new PoolSizeResult(agents.Count, 0);
			}
		}

		sealed class StubStrategyFactory(PoolSizeStrategy type, Func<int> calculate) : IPoolSizeStrategyFactory
		{
			public PoolSizeStrategy Type => type;
			public IPoolSizeStrategy Create(JsonObject config) => new StubStrategy(calculate);
		}

		sealed class StubStrategy(Func<int> calculate) : IPoolSizeStrategy
		{
			public string Name => "Stub";
			public Task<PoolSizeResult> CalculatePoolSizeAsync(IPoolConfig pool, List<IAgent> agents, CancellationToken cancellationToken = default)
				=> Task.FromResult(new PoolSizeResult(agents.Count, calculate()));
		}

		private FleetService GetFleetService(IFleetManager fleetManager, bool isDowntimeActive = false, IEnumerable<IPoolSizeStrategyFactory>? extraFactories = null, IFleetManagerFactory? fleetManagerFactory = null)
		{
			ILoggerFactory loggerFactory = ServiceProvider.GetRequiredService<ILoggerFactory>();
			IOptions<ComputeServerConfig> serverSettingsOpt = ServiceProvider.GetRequiredService<IOptions<ComputeServerConfig>>();
			serverSettingsOpt.Value.FleetManagerV2 = FleetManagerType.AwsReuse;

			IEnumerable<IPoolSizeStrategyFactory> factories = (extraFactories ?? []).Concat(ServiceProvider.GetRequiredService<IEnumerable<IPoolSizeStrategyFactory>>()).ToList();
			_shadows = new ShadowPoolSizeService(factories, Clock, Meter, loggerFactory.CreateLogger<ShadowPoolSizeService>());
			FleetService service = new(
				AgentService, PoolCollection, new DowntimeServiceStub(isDowntimeActive),
				fleetManagerFactory ?? new StubFleetManagerFactory(fleetManager), Clock, factories, serverSettingsOpt, Tracer, [_shadows], loggerFactory.CreateLogger<FleetService>());

			return service;
		}
	}

	[TestClass]
	public class PoolSizeStrategyFactoryTest : BuildTestSetup
	{
		private static int s_poolCount;

		[TestMethod]
		public async Task CreateJobQueueFromLegacySettingsAsync()
		{
			IPool pool1 = await CreatePoolAsync(new PoolConfig { Name = "test1", SizeStrategy = PoolSizeStrategy.JobQueue });
			Assert.AreEqual(typeof(JobQueueStrategy), FleetService.CreatePoolSizeStrategy(pool1).GetType());

			IPool pool2 = await CreatePoolAsync(new PoolConfig { Name = "test2", SizeStrategy = PoolSizeStrategy.JobQueue, JobQueueSettings = new JobQueueSettings(22, 33) });
			IPoolSizeStrategy s = FleetService.CreatePoolSizeStrategy(pool2);
			Assert.AreEqual(typeof(JobQueueStrategy), s.GetType());
			Assert.AreEqual(22.0, ((JobQueueStrategy)s).Settings.ScaleOutFactor);
			Assert.AreEqual(33.0, ((JobQueueStrategy)s).Settings.ScaleInFactor);
		}

		[TestMethod]
		public async Task CreateLeaseUtilizationFromLegacySettingsAsync()
		{
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = "test1", SizeStrategy = PoolSizeStrategy.LeaseUtilization });
			Assert.AreEqual(typeof(LeaseUtilizationStrategy), FleetService.CreatePoolSizeStrategy(pool).GetType());
		}

		[TestMethod]
		public async Task CreateJobQueueStrategyAsync()
		{
			IPoolSizeStrategy s = await CreateStrategyAsync(new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{\"ScaleOutFactor\": 100, \"ScaleInFactor\": 200}"));
			Assert.AreEqual(typeof(JobQueueStrategy), s.GetType());
			Assert.AreEqual(100.0, ((JobQueueStrategy)s).Settings.ScaleOutFactor);
			Assert.AreEqual(200.0, ((JobQueueStrategy)s).Settings.ScaleInFactor);
		}

		[TestMethod]
		public async Task CreateLeaseUtilizationStrategyAsync()
		{
			string config = "{\"SampleTimeSec\": 10, \"NumSamples\": 20, \"NumSamplesForResult\": 30}";
			IPoolSizeStrategy s = await CreateStrategyAsync(new PoolSizeStrategyInfo(PoolSizeStrategy.LeaseUtilization, null, config));
			Assert.AreEqual(typeof(LeaseUtilizationStrategy), s.GetType());
			Assert.AreEqual(10, ((LeaseUtilizationStrategy)s).Settings.SampleTimeSec);
			Assert.AreEqual(20, ((LeaseUtilizationStrategy)s).Settings.NumSamples);
			Assert.AreEqual(30, ((LeaseUtilizationStrategy)s).Settings.NumSamplesForResult);
		}

		[TestMethod]
		public async Task CreateLeaseUtilizationAwsMetricStrategyAsync()
		{
			string config = "{\"SamplePeriodSec\": 123, \"CloudWatchNamespace\": \"myNs\"}";
			IPoolSizeStrategy s = await CreateStrategyAsync(new PoolSizeStrategyInfo(PoolSizeStrategy.LeaseUtilizationAwsMetric, null, config));
			Assert.AreEqual(typeof(LeaseUtilizationAwsMetricStrategy), s.GetType());
			Assert.AreEqual(123, ((LeaseUtilizationAwsMetricStrategy)s).Settings.SamplePeriodSec);
			Assert.AreEqual("myNs", ((LeaseUtilizationAwsMetricStrategy)s).Settings.CloudWatchNamespace);
		}

		[TestMethod]
		public async Task CreateStrategyWithExtraAgentCountAsync()
		{
			IPoolSizeStrategy s = await CreateStrategyAsync(new PoolSizeStrategyInfo(PoolSizeStrategy.NoOp, null, "{}", 39));
			PoolSizeResult result = await s.CalculatePoolSizeAsync(null!, new List<IAgent>());
			Assert.AreEqual(39, result.DesiredAgentCount);
		}

		[TestMethod]
		public async Task EmptyOrInvalidJsonConfigAsync()
		{
			await CreateStrategyAsync(new PoolSizeStrategyInfo(PoolSizeStrategy.LeaseUtilization, null, ""));
			await CreateStrategyAsync(new PoolSizeStrategyInfo(PoolSizeStrategy.LeaseUtilization, null, "{}"));
			await CreateStrategyAsync(new PoolSizeStrategyInfo(PoolSizeStrategy.LeaseUtilization, null, "  {} "));

			await ThrowsDerivedExceptionAsync<JsonException>(() => CreateStrategyAsync(new PoolSizeStrategyInfo(PoolSizeStrategy.LeaseUtilization, null, "BAD_JSON")));
		}

		static async Task<bool> ThrowsDerivedExceptionAsync<T>(Func<Task> func) where T : Exception
		{
			try
			{
				await func();
				return false;
			}
			catch (T)
			{
				return true;
			}
			catch
			{
				return false;
			}
		}

		[TestMethod]
		public async Task CreateNoOpStrategyAsync()
		{
			IPoolSizeStrategy s = await CreateStrategyAsync(new PoolSizeStrategyInfo(PoolSizeStrategy.NoOp, null, "{}"));
			Assert.AreEqual(typeof(NoOpPoolSizeStrategy), s.GetType());
		}

		[TestMethod]
		public async Task UnknownConfigFieldsAreIgnoredAsync()
		{
			IPoolSizeStrategy s = await CreateStrategyAsync(new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{\"BAD-PROPERTY\": 1337}"));
			Assert.AreEqual(typeof(JobQueueStrategy), s.GetType());
			Assert.AreEqual(0.25, ((JobQueueStrategy)s).Settings.ScaleOutFactor);
			Assert.AreEqual(0.9, ((JobQueueStrategy)s).Settings.ScaleInFactor);
		}

		[TestMethod]
		public async Task ConfigHandlesMixedCaseAsync()
		{
			IPoolSizeStrategy s = await CreateStrategyAsync(new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, null, "{\"scaleOutFactor\": 100, \"SCALEINFACTOR\": 200}"));
			Assert.AreEqual(typeof(JobQueueStrategy), s.GetType());
			Assert.AreEqual(100.0, ((JobQueueStrategy)s).Settings.ScaleOutFactor);
			Assert.AreEqual(200.0, ((JobQueueStrategy)s).Settings.ScaleInFactor);
		}

		[TestMethod]
		public async Task CreateFromEmptyStrategyListAsync()
		{
			IPoolSizeStrategy s = await CreateStrategyAsync();
			Assert.AreEqual(typeof(NoOpPoolSizeStrategy), s.GetType());
		}

		[TestMethod]
		public async Task ConditionSimpleAsync()
		{
			IPoolSizeStrategy s = await CreateStrategyAsync(
				new PoolSizeStrategyInfo(PoolSizeStrategy.LeaseUtilization, "false", "{}"),
				new PoolSizeStrategyInfo(PoolSizeStrategy.JobQueue, "true", "{\"ScaleOutFactor\": 100, \"ScaleInFactor\": 200}")
			);
			Assert.AreEqual(typeof(JobQueueStrategy), s.GetType());
		}

		[TestMethod]
		public void ConditionYear()
		{
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 1, 12, 0, 0, DateTimeKind.Utc), "timeUtcYear == 2022"));
			Assert.IsTrue(EvalCondition(new DateTime(1900, 1, 1, 12, 0, 0, DateTimeKind.Utc), "timeUtcYear == 1900"));
			Assert.IsFalse(EvalCondition(new DateTime(2050, 5, 1, 12, 0, 0, DateTimeKind.Utc), "timeUtcYear == 3"));
		}

		[TestMethod]
		public void ConditionMonth()
		{
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 1, 12, 0, 0, DateTimeKind.Utc), "timeUtcMonth == 9"));
			Assert.IsTrue(EvalCondition(new DateTime(2022, 1, 1, 12, 0, 0, DateTimeKind.Utc), "timeUtcMonth == 1"));
			Assert.IsFalse(EvalCondition(new DateTime(2022, 5, 1, 12, 0, 0, DateTimeKind.Utc), "timeUtcMonth == 3"));
		}

		[TestMethod]
		public void ConditionDay()
		{
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 1, 12, 0, 0, DateTimeKind.Utc), "timeUtcDay == 1"));
			Assert.IsTrue(EvalCondition(new DateTime(2022, 1, 31, 12, 0, 0, DateTimeKind.Utc), "timeUtcDay == 31"));
			Assert.IsFalse(EvalCondition(new DateTime(2022, 5, 5, 12, 0, 0, DateTimeKind.Utc), "timeUtcDay == 3"));
		}

		[TestMethod]
		public void ConditionDayOfWeek()
		{
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 5, 15, 0, 0, DateTimeKind.Utc), "dayOfWeek == 'monday'")); // A Monday
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 5, 15, 0, 0, DateTimeKind.Utc), "dayOfWeek == 'Monday'")); // A Monday
			Assert.IsFalse(EvalCondition(new DateTime(2022, 9, 6, 15, 0, 0, DateTimeKind.Utc), "dayOfWeek == 'monday'")); // A Tuesday

			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 5, 15, 0, 0, DateTimeKind.Utc), "timeUtcDayOfWeek == 'monday'")); // A Monday
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 5, 15, 0, 0, DateTimeKind.Utc), "timeUtcDayOfWeek == 'Monday'")); // A Monday
			Assert.IsFalse(EvalCondition(new DateTime(2022, 9, 6, 15, 0, 0, DateTimeKind.Utc), "timeUtcDayOfWeek == 'monday'")); // A Tuesday
		}

		[TestMethod]
		public void ConditionHour()
		{
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 5, 15, 0, 0, DateTimeKind.Utc), "timeUtcHour == 15"));
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 5, 7, 0, 0, DateTimeKind.Utc), "timeUtcHour == 7"));
			Assert.IsFalse(EvalCondition(new DateTime(2022, 9, 5, 15, 0, 0, DateTimeKind.Utc), "timeUtcHour == 3"));
		}

		[TestMethod]
		public void ConditionMin()
		{
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 5, 15, 55, 0, DateTimeKind.Utc), "timeUtcMin == 55"));
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 5, 7, 0, 0, DateTimeKind.Utc), "timeUtcMin == 0"));
			Assert.IsFalse(EvalCondition(new DateTime(2022, 9, 5, 15, 1, 0, DateTimeKind.Utc), "timeUtcMin == 2"));
		}

		[TestMethod]
		public void ConditionSec()
		{
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 5, 15, 0, 0, DateTimeKind.Utc), "timeUtcSec == 0"));
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 5, 7, 0, 1, DateTimeKind.Utc), "timeUtcSec == 1"));
			Assert.IsTrue(EvalCondition(new DateTime(2022, 9, 5, 7, 0, 15, DateTimeKind.Utc), "timeUtcSec > 5"));
			Assert.IsFalse(EvalCondition(new DateTime(2022, 9, 5, 15, 0, 55, DateTimeKind.Utc), "timeUtcSec == 3"));
		}

		private bool EvalCondition(DateTime now, string condition)
		{
			Clock.UtcNow = now;
			return EpicGames.Horde.Common.Condition.Parse(condition).Evaluate(FleetService.GetPropValues);
		}

		private async Task<IPoolSizeStrategy> CreateStrategyAsync(params PoolSizeStrategyInfo[] infos)
		{
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = "testPool-" + s_poolCount++, EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0, SizeStrategy = PoolSizeStrategy.NoOp, SizeStrategies = infos.ToList() });
			return FleetService.CreatePoolSizeStrategy(pool);
		}
	}

	[TestClass]
	public class FleetManagerFactoryTest : BuildTestSetup
	{
		private static int s_poolCount;

		[TestMethod]
		public async Task CreateNoOpAsync()
		{
			IFleetManager fm = await CreateFleetManagerAsync(new FleetManagerInfo(FleetManagerType.NoOp, null, "{}"));
			Assert.AreEqual(typeof(NoOpFleetManager), fm.GetType());
		}

		[TestMethod]
		public async Task CreateAwsAsync()
		{
			IFleetManager fm = await CreateFleetManagerAsync(new FleetManagerInfo(FleetManagerType.Aws, null, "{\"ImageId\": \"bogusImageId\"}"));
			Assert.AreEqual(typeof(AwsFleetManager), fm.GetType());
			Assert.AreEqual("bogusImageId", ((AwsFleetManager)fm).Settings.ImageId);
		}

		[TestMethod]
		public async Task CreateAwsReuseAsync()
		{
			IFleetManager fm = await CreateFleetManagerAsync(new FleetManagerInfo(FleetManagerType.AwsReuse, null, "{\"InstanceTypes\": [\"foo\", \"bar\"]}"));
			Assert.AreEqual(typeof(AwsReuseFleetManager), fm.GetType());
			Assert.AreEqual("foo", ((AwsReuseFleetManager)fm).Settings.InstanceTypes![0]);
			Assert.AreEqual("bar", ((AwsReuseFleetManager)fm).Settings.InstanceTypes![1]);
		}

		[TestMethod]
		public async Task CreateAwsAsgAsync()
		{
			IFleetManager fm = await CreateFleetManagerAsync(new FleetManagerInfo(FleetManagerType.AwsAsg, null, "{\"Name\": \"bogusName\"}"));
			Assert.AreEqual(typeof(AwsAsgFleetManager), fm.GetType());
			Assert.AreEqual("bogusName", ((AwsAsgFleetManager)fm).Settings.Name);
		}

		[TestMethod]
		public async Task UnknownConfigFieldsAreIgnoredAsync()
		{
			IFleetManager fm = await CreateFleetManagerAsync(new FleetManagerInfo(FleetManagerType.AwsAsg, null, "{\"Name\": \"bogusName\", \"BAD-PROPERTY\": 1337}"));
			Assert.AreEqual(typeof(AwsAsgFleetManager), fm.GetType());
			Assert.AreEqual("bogusName", ((AwsAsgFleetManager)fm).Settings.Name);
		}

		[TestMethod]
		public async Task EmptyConfigThrowsExceptionAsync()
		{
			IFleetManager fm = await CreateFleetManagerAsync(new FleetManagerInfo(FleetManagerType.AwsRecycle, null, ""));
			Assert.AreEqual(typeof(AwsRecyclingFleetManager), fm.GetType());
			Assert.IsNull(((AwsRecyclingFleetManager)fm).Settings.InstanceTypes);
		}

		[TestMethod]
		public async Task CreateFromEmptyListAsync()
		{
			IFleetManager fm = await CreateFleetManagerAsync();
			Assert.AreEqual(typeof(NoOpFleetManager), fm.GetType());
		}

		[TestMethod]
		public async Task ConditionSimpleAsync()
		{
			IFleetManager s = await CreateFleetManagerAsync(
				new FleetManagerInfo(FleetManagerType.Aws, "false", "{}"),
				new FleetManagerInfo(FleetManagerType.AwsReuse, "true", "{\"ScaleOutFactor\": 100, \"ScaleInFactor\": 200}")
			);
			Assert.AreEqual(typeof(AwsReuseFleetManager), s.GetType());
		}

		private async Task<IFleetManager> CreateFleetManagerAsync(params FleetManagerInfo[] infos)
		{
			IPool pool = await CreatePoolAsync(new PoolConfig { Name = "testPool-" + s_poolCount++, EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0, FleetManagers = infos.ToList(), SizeStrategy = PoolSizeStrategy.NoOp });
			return FleetService.CreateFleetManager(pool);
		}
	}
}
