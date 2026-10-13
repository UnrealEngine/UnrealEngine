// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Concurrent;
using System.Diagnostics.Metrics;
using EpicGames.Horde.Agents.Pools;
using HordeServer.Agents.Pools;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace HordeServer.Agents.Fleet
{
	using JsonObject = System.Text.Json.Nodes.JsonObject;

	/// <summary>
	/// Runs each pool's shadow size strategies after the fleet service has scaled it, and exports how the pool's own strategy and its shadows
	/// would size it. Shadow results are never applied.
	/// </summary>
	public sealed class ShadowPoolSizeService : IPoolSizeObserver, IDisposable
	{
		const int MaxParallelTasks = 10;

		readonly IEnumerable<IPoolSizeStrategyFactory> _poolSizeStrategyFactories;
		readonly IClock _clock;
		readonly ILogger<ShadowPoolSizeService> _logger;
		readonly ConcurrentDictionary<PoolId, PoolSizeSnapshot> _poolSizes = new();
		readonly ConcurrentDictionary<(PoolId, int), byte> _refusedShadows = new(); // Warned about once each
		long _snapshotGeneration;
		Task _shadowPass = Task.CompletedTask;
		volatile bool _disposed;

		/// <summary>
		/// How each of a pool's strategies sized it on the last tick, replaced whole every tick. Generation is unique per primary sizing,
		/// so a shadow result from an earlier tick can tell it is no longer current.
		/// </summary>
		internal record PoolSizeSnapshot(int CurrentAgents, IReadOnlyList<StrategySize> Strategies, long Generation, DateTime Time);

		/// <summary>
		/// Agent count one strategy wanted for a pool
		/// </summary>
		internal record StrategySize(string Strategy, bool Shadow, int DesiredAgents);

		/// <summary>
		/// Snapshots older than this are not exported, so a server that stops winning the fleet tick stops reporting. Four ticks.
		/// </summary>
		static readonly TimeSpan s_snapshotMaxAge = TimeSpan.FromMinutes(2);

		internal IReadOnlyDictionary<PoolId, PoolSizeSnapshot> PoolSizes => _poolSizes;

		/// <summary>
		/// How long shadow strategies may run each tick, after every pool has been scaled. Half the 30 s tick.
		/// </summary>
		internal TimeSpan ShadowDeadline { get; set; } = TimeSpan.FromSeconds(15);

		/// <summary>
		/// Completes when the tick stops waiting for shadow strategies; replaceable so tests decide when the deadline passes
		/// </summary>
		internal Func<CancellationToken, Task> WaitForShadowDeadlineAsync { get; set; }

		/// <summary>
		/// The latest shadow pass, which may still be running after its tick stopped waiting for it
		/// </summary>
		internal Task ShadowPass => _shadowPass;

		/// <summary>
		/// Constructor
		/// </summary>
		public ShadowPoolSizeService(IEnumerable<IPoolSizeStrategyFactory> poolSizeStrategyFactories, IClock clock, Meter meter, ILogger<ShadowPoolSizeService> logger)
		{
			_poolSizeStrategyFactories = poolSizeStrategyFactories;
			_clock = clock;
			_logger = logger;

			WaitForShadowDeadlineAsync = ct => Task.Delay(ShadowDeadline, ct);

			// Desired agent counts of each pool's strategy and its shadow strategies, to compare how each would size the pool
			meter.CreateObservableGauge("horde.fleet.pool.desiredAgents", MeasureDesiredAgents);
			meter.CreateObservableGauge("horde.fleet.pool.currentAgents", MeasureCurrentAgents);
		}

		/// <inheritdoc/>
		public void Dispose()
		{
			// Gauges cannot be removed from a shared meter, so their callbacks stay registered; they report nothing once this service is gone
			_disposed = true;
			_poolSizes.Clear();
		}

		internal IEnumerable<Measurement<int>> MeasureDesiredAgents()
			=> CurrentSnapshots().SelectMany(x => x.Value.Strategies.Select(y => new Measurement<int>(y.DesiredAgents,
				new KeyValuePair<string, object?>("pool", x.Key.ToString()), new KeyValuePair<string, object?>("strategy", y.Strategy), new KeyValuePair<string, object?>("shadow", y.Shadow))));

		internal IEnumerable<Measurement<int>> MeasureCurrentAgents()
			=> CurrentSnapshots().Select(x => new Measurement<int>(x.Value.CurrentAgents, new KeyValuePair<string, object?>("pool", x.Key.ToString())));

		IEnumerable<KeyValuePair<PoolId, PoolSizeSnapshot>> CurrentSnapshots()
		{
			if (_disposed)
			{
				return [];
			}
			DateTime utcNow = _clock.UtcNow;
			return _poolSizes.Where(x => utcNow - x.Value.Time <= s_snapshotMaxAge);
		}

		/// <inheritdoc/>
		public async Task OnPoolsScaledAsync(IReadOnlyList<ScaledPool> pools, CancellationToken cancellationToken)
		{
			// Pools that are no longer configured, or whose sizing threw, stop reporting sizes
			HashSet<PoolId> poolIds = pools.Select(x => x.Pool.Id).ToHashSet();
			foreach (PoolId poolId in _poolSizes.Keys.Where(x => !poolIds.Contains(x)).ToList())
			{
				_poolSizes.TryRemove(poolId, out _);
			}

			// Only this tick's sizes: a shadow that hangs or was removed stops reporting, at the cost of its series missing until its pass finishes
			foreach (ScaledPool pool in pools)
			{
				_poolSizes[pool.Pool.Id] = new PoolSizeSnapshot(pool.Result.CurrentAgentCount, [new StrategySize(pool.Strategy, false, pool.Result.ProposedAgentCount ?? pool.Result.DesiredAgentCount)],
					Interlocked.Increment(ref _snapshotGeneration), _clock.UtcNow);
			}

			// Shadows only report, so the tick stops waiting for them at a deadline well inside it. A pass left running is cancelled, its late
			// results never replace a newer snapshot, and no new pass starts until it ends.
			List<ScaledPool> poolsWithShadows = pools.Where(x => x.Pool.ShadowSizeStrategies is { Count: > 0 }).ToList();
			if (poolsWithShadows.Count == 0)
			{
				return;
			}
			if (!_shadowPass.IsCompleted)
			{
				_logger.LogWarning("Shadow pool size strategies from an earlier tick are still running; none run this tick");
				return;
			}

			// Completes asynchronously, so whatever stops the shadows never runs their cancellation callbacks inline
			TaskCompletionSource stopShadows = new(TaskCreationOptions.RunContinuationsAsynchronously);
			Task pass = RunShadowPassAsync(poolsWithShadows, stopShadows, cancellationToken);
			_shadowPass = pass;

			using CancellationTokenSource deadlineCts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			if (await Task.WhenAny(pass, WaitForShadowDeadlineAsync(deadlineCts.Token)) != pass)
			{
				bool tickCancelled = cancellationToken.IsCancellationRequested; // Then the shadows are being cancelled already, and no deadline passed
				stopShadows.TrySetResult();
				if (!tickCancelled)
				{
					_logger.LogWarning("Shadow pool size strategies ran past {Deadline}; stopped waiting for them", ShadowDeadline);
				}
			}
			await deadlineCts.CancelAsync();
		}

		/// <summary>
		/// Runs the shadow strategies until they finish, or cancels them once asked to stop or the tick is cancelled
		/// </summary>
		async Task RunShadowPassAsync(List<ScaledPool> pools, TaskCompletionSource stop, CancellationToken tickToken)
		{
			// Cancellation callbacks run on the cancelling thread and a strategy's may block, so shadows are cancelled from this pass instead. Not linked
			// to the tick's token for the same reason: that would run them inline on whatever cancels the tick, such as shutdown.
			using CancellationTokenSource shadowCts = new();
			using CancellationTokenRegistration onTickCancelled = tickToken.Register(() => stop.TrySetResult());
			Task work = RunShadowStrategiesAsync(pools, shadowCts.Token);
			if (await Task.WhenAny(work, stop.Task) != work)
			{
				try
				{
					await shadowCts.CancelAsync();
				}
				catch (Exception ex)
				{
					_logger.LogWarning(ex, "Cancelling shadow pool size strategies failed");
				}
				await work;
			}
		}

		async Task RunShadowStrategiesAsync(List<ScaledPool> pools, CancellationToken cancellationToken)
		{
			try
			{
				ParallelOptions options = new() { MaxDegreeOfParallelism = MaxParallelTasks, CancellationToken = cancellationToken };
				await Parallel.ForEachAsync(pools, options, async (input, innerCt) =>
					await UpdateShadowSizesAsync(input.Pool, input.Agents, innerCt));
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Shadow pool size strategies failed");
			}
		}

		/// <summary>
		/// Adds the sizes of a pool's shadow strategies to the size recorded for its own strategy
		/// </summary>
		async Task UpdateShadowSizesAsync(IPoolConfig pool, List<IAgent> agents, CancellationToken cancellationToken)
		{
			if (!_poolSizes.TryGetValue(pool.Id, out PoolSizeSnapshot? primary))
			{
				return;
			}
			List<StrategySize> sizes = [.. primary.Strategies.Where(x => !x.Shadow), .. await RunShadowSizeStrategiesAsync(pool, agents, cancellationToken)];
			// Only onto the snapshot these shadows started from: a newer tick may have replaced it while they ran
			_poolSizes.TryUpdate(pool.Id, primary with { Strategies = sizes }, primary);
		}

		/// <summary>
		/// Runs a pool's shadow strategies and returns how they would have sized it
		/// </summary>
		async Task<List<StrategySize>> RunShadowSizeStrategiesAsync(IPoolConfig pool, List<IAgent> agents, CancellationToken cancellationToken)
		{
			List<StrategySize> sizes = new();
			int index = -1;
			foreach (PoolSizeStrategyInfo info in pool.ShadowSizeStrategies ?? [])
			{
				index++;
				IPoolSizeStrategy? strategy = null;
				try
				{
					if (info.Condition != null && !info.Condition.Evaluate(name => FleetService.GetPropValuesAt(_clock.UtcNow, name)))
					{
						continue;
					}

					// A shadow must not act: strategies that publish metrics for AWS scaling policies would scale the fleet, or contend with the pool's own datapoints
					JsonObject? config = info.Config;
					if (info.Type == PoolSizeStrategy.ComputeDemandAwsMetric)
					{
						config = (JsonObject?)info.Config?.DeepClone() ?? new JsonObject();
						config["publishMetrics"] = false;
					}
					else if (info.Type is PoolSizeStrategy.ComputeQueueAwsMetric or PoolSizeStrategy.LeaseUtilizationAwsMetric)
					{
						if (_refusedShadows.TryAdd((pool.Id, index), 0))
						{
							_logger.LogWarning("Shadow strategy {Type} for {PoolId} publishes CloudWatch metrics that AWS policies may scale on; not running it", info.Type, pool.Id);
						}
						continue;
					}

					strategy = FleetService.CreatePoolSizeStrategy(_poolSizeStrategyFactories, info, config);
					PoolSizeResult result = await strategy.CalculatePoolSizeAsync(pool, agents, cancellationToken);
					int desired = result.ProposedAgentCount ?? result.DesiredAgentCount;
					// Named by position too, so two shadows of one type with different settings report apart
					sizes.Add(new StrategySize($"{strategy.Name}[{index}]", true, desired));
					_logger.LogDebug("Shadow strategy {Strategy} for {PoolId}: Current={Current} Desired={Desired}", strategy.Name, pool.Id, result.CurrentAgentCount, desired);
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					throw;
				}
				catch (Exception ex)
				{
					// One failing shadow must not stop the others
					_logger.LogWarning(ex, "Shadow pool size strategy {Strategy} failed for {PoolId}", strategy?.Name ?? info.Type.ToString(), pool.Id);
				}
			}
			return sizes;
		}
	}
}
