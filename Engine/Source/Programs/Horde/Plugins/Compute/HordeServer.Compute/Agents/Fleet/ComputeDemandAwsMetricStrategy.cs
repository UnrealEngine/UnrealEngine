// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Net;
using Amazon.CloudWatch;
using Amazon.CloudWatch.Model;
using EpicGames.Core;
using EpicGames.Horde.Agents;
using EpicGames.Horde.Compute;
using HordeServer.Agents.Pools;
using HordeServer.Compute;
using HordeServer.Utilities;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;

namespace HordeServer.Agents.Fleet;

/// <summary>
/// Settings for <see cref="ComputeDemandAwsMetricStrategy" />
/// </summary>
public class ComputeDemandAwsMetricSettings
{
	/// <summary>
	/// Compute cluster whose demand to publish
	/// </summary>
	public string ComputeClusterId { get; set; } = "default";

	/// <summary>
	/// Whether to send the metrics to CloudWatch, also as a shadow strategy. AWS scaling policies may act on them.
	/// </summary>
	public bool PublishMetrics { get; set; } = true;

	/// <summary>
	/// Pool name sessions report demand for. Defaults to this pool's ID. Empty selects sessions that report no pool.
	/// </summary>
	public string? DemandPool { get; set; }

	/// <summary>
	/// AWS CloudWatch namespace to write metrics in
	/// </summary>
	public string Namespace { get; set; } = "Horde";

	/// <summary>
	/// Fraction of capacity demand should fill, used for the published desired core count. Values above 1 count as 1 and positive values below 0.01
	/// as 0.01; zero, negative or non-finite values fall back to the default, 0.85.
	/// </summary>
	public double TargetUtilization { get; set; } = ComputeDemandAwsMetricStrategy.DefaultTargetUtilization;

	/// <summary>
	/// Cores per agent for turning desired cores into a desired agent count when the pool's agents report no cores, including when it has none. Otherwise their average is used.
	/// </summary>
	public int CoresPerAgent { get; set; } = 16;
}

/// <summary>
/// Publishes a pool's compute demand to AWS CloudWatch, for an AWS auto-scaling policy to scale the fleet on. It never resizes the pool itself:
/// the desired count is always the current one, and the agent count demand needs is only proposed, for comparing it against the pool's own strategy.
/// </summary>
public class ComputeDemandAwsMetricStrategy : IPoolSizeStrategy
{
	internal const double DefaultTargetUtilization = 0.85;

	/// <summary>
	/// Status key holding the agent count this strategy would size the pool to
	/// </summary>
	public const string ProposedAgentsStatusKey = "ProposedAgents";

	internal ComputeDemandAwsMetricSettings Settings { get; }

	readonly ComputeService _computeService;
	readonly IAmazonCloudWatch _cloudWatch;
	readonly IClock _clock;
	readonly ILogger _logger;

	internal ComputeDemandAwsMetricStrategy(ComputeService computeService, IAmazonCloudWatch cloudWatch, ComputeDemandAwsMetricSettings settings, IClock clock, ILogger logger)
	{
		_computeService = computeService;
		_cloudWatch = cloudWatch;
		Settings = settings;
		_clock = clock;
		_logger = logger;
	}

	/// <inheritdoc/>
	public string Name { get; } = "ComputeDemandAwsMetric";

	/// <inheritdoc/>
	public async Task<PoolSizeResult> CalculatePoolSizeAsync(IPoolConfig pool, List<IAgent> agents, CancellationToken cancellationToken = default)
	{
		using TelemetrySpan span = OpenTelemetryTracers.Horde.StartActiveSpan($"{nameof(ComputeDemandAwsMetricStrategy)}.{nameof(CalculatePoolSizeAsync)}");
		span.SetAttribute(OpenTelemetryTracers.DatadogResourceAttribute, pool.Id.ToString());

		ClusterId clusterId = new(Settings.ComputeClusterId);
		string demandPool = Settings.DemandPool ?? pool.Id.ToString();
		ComputeDemand? demand = (await _computeService.GetComputeDemandAsync()).FirstOrDefault(x => x.ClusterId == clusterId && x.Pool == demandPool);

		DateTime utcNow = _clock.UtcNow;
		long demandCores = demand?.CoresDecayed ?? 0;
		int[] agentCores = agents.Select(x => x.Resources.TryGetValue(KnownResourceNames.LogicalCores, out int cores) ? Math.Max(0, cores) : 0).ToArray();
		int capacityCores = agentCores.Sum();
		// A NaN or non-positive setting would make every count NaN, which CloudWatch rejects
		double targetUtilization = Double.IsFinite(Settings.TargetUtilization) && Settings.TargetUtilization > 0 ? Math.Min(Settings.TargetUtilization, 1.0) : DefaultTargetUtilization;
		double desiredCores = Math.Ceiling(demandCores / Math.Max(targetUtilization, 0.01));
		// Averaged over the agents that report cores, so one that reports none does not halve the size of the rest
		int agentsWithCores = agentCores.Count(x => x > 0);
		double coresPerAgent = agentsWithCores > 0 ? capacityCores / (double)agentsWithCores : Math.Max(1, Settings.CoresPerAgent);
		double desiredAgents = Math.Ceiling(desiredCores / coresPerAgent);

		List<Dimension> dimensions = new()
		{
			new() { Name = "Pool", Value = pool.Id.ToString() },
			new() { Name = "ComputeCluster", Value = Settings.ComputeClusterId },
		};
		MetricDatum Datum(string name, double value, StandardUnit unit) => new() { MetricName = name, Dimensions = dimensions, Unit = unit, Value = value, TimestampUtc = utcNow, StorageResolution = 1 };
		List<MetricDatum> metricDatums = new()
		{
			Datum("ComputeDemandCores", demandCores, StandardUnit.Count),
			Datum("ComputeNeededCores", demand?.CoresNeeded ?? 0, StandardUnit.Count),
			Datum("ComputeQueueDepthCores", demand?.QueueDepth ?? 0, StandardUnit.Count),
			Datum("ComputeCapacityCores", capacityCores, StandardUnit.Count),
			Datum("ComputeDesiredCores", desiredCores, StandardUnit.Count),
			Datum("ComputeOldestWaitSeconds", demand?.OldestWait.TotalSeconds ?? 0, StandardUnit.Seconds),
			Datum("ComputeDesiredAgents", desiredAgents, StandardUnit.Count),
			Datum("ComputeCurrentAgents", agents.Count, StandardUnit.Count),
		};

		if (Settings.PublishMetrics)
		{
			PutMetricDataResponse response = await _cloudWatch.PutMetricDataAsync(new PutMetricDataRequest { Namespace = Settings.Namespace, MetricData = metricDatums }, cancellationToken);
			if (response.HttpStatusCode != HttpStatusCode.OK)
			{
				_logger.LogError("Unable to put compute demand metrics for pool {PoolId} in CloudWatch namespace {Namespace}: HTTP {StatusCode}", pool.Id, Settings.Namespace, (int)response.HttpStatusCode);
			}
		}

		Dictionary<string, object> status = new()
		{
			["DemandCores"] = demandCores,
			["CapacityCores"] = capacityCores,
			["DesiredCores"] = desiredCores,
			["DesiredAgents"] = desiredAgents,
		};
		// Metrics only: an AWS policy sizes the fleet, so Horde keeps the current count
		int proposedAgents = (int)Math.Min(desiredAgents, Int32.MaxValue);
		status[ProposedAgentsStatusKey] = proposedAgents;
		return new PoolSizeResult(agents.Count, agents.Count, status) { ProposedAgentCount = proposedAgents };
	}
}

/// <summary>
/// Factory for <see cref="ComputeDemandAwsMetricStrategy"/>
/// </summary>
public class ComputeDemandAwsMetricStrategyFactory : PoolSizeStrategyFactory<ComputeDemandAwsMetricSettings>
{
	readonly ComputeService _computeService;
	readonly IAmazonCloudWatch _cloudWatch;
	readonly IClock _clock;
	readonly ILogger<ComputeDemandAwsMetricStrategy> _logger;

	/// <summary>
	/// Constructor
	/// </summary>
	public ComputeDemandAwsMetricStrategyFactory(ComputeService computeService, IAmazonCloudWatch cloudWatch, IClock clock, ILogger<ComputeDemandAwsMetricStrategy> logger)
		: base(PoolSizeStrategy.ComputeDemandAwsMetric)
	{
		_computeService = computeService;
		_cloudWatch = cloudWatch;
		_clock = clock;
		_logger = logger;
	}

	/// <inheritdoc/>
	public override IPoolSizeStrategy Create(ComputeDemandAwsMetricSettings settings)
		=> new ComputeDemandAwsMetricStrategy(_computeService, _cloudWatch, settings, _clock, _logger);
}
