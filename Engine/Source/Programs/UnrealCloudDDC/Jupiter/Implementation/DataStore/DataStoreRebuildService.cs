// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.DataStore;

/// <summary>
/// Runs the rebuild that garbage collection used to trigger, once a day in the regional traffic trough instead of on
/// every five minute poll that happened to retire a segment. The same schedule packs pending Block values and
/// reclaims partially obsolete blocks, including partitions without collected segments.
///
/// The trigger it replaces is binary: one expired segment out of ~3,000 costs the same full log replay a thousand
/// would, and nearly half of all collection passes retire a single file. That put every partition through a complete
/// replay roughly every fifteen minutes, all day, competing with live serving traffic. Replay size is unchanged -
/// deletion still happens on the frequent poll - so what this removes is purely the frequency.
///
/// It also removes a stall class from peak hours as a side effect: a rebuild opens by flushing the log, which
/// announces a segment, which spawns an incremental hydration on every pod. Concentrating rebuilds into the quiet
/// window concentrates those with them.
/// </summary>
public class DataStoreRebuildService : CronService
{
	private readonly IServiceProvider _provider;
	private readonly IOptionsMonitor<DataStoreSettings> _settings;
	private readonly ILogger<DataStoreRebuildService> _logger;
	private static readonly Counter<long> s_outcomes = DataStoreTelemetry.Meter.CreateCounter<long>("datastore.maintenance.outcome");

	// Observable callbacks capture this service, so their meter must not outlive it.
	private readonly Meter _meter = new Meter(DataStoreTelemetry.Name);

	public DataStoreRebuildService(IServiceProvider provider, IOptionsMonitor<DataStoreSettings> settings, IOptionsMonitor<JupiterSettings> jupiterSettings, ILogger<DataStoreRebuildService> logger) : base("DataStoreRebuildService", jupiterSettings, logger)
	{
		_provider = provider;
		_settings = settings;
		_logger = logger;

		// These two replace the count backstop that was considered and left out, so the deferral can be watched before
		// anything is built to bound it. Gauges rather than counters: the value drops to zero once a day when the pass
		// runs, and a cumulative counter would have that diffed away before it reached Datadog.
		_meter.CreateObservableGauge(
			"datastore.rebuild.pending_segments",
			ObservePendingSegments,
			description: "Segments garbage collected out from under a resident partition that have not been dropped from memory yet. Answers whether deferring the rebuild is growing without bound.");
		_meter.CreateObservableGauge(
			"datastore.rebuild.pending_age",
			ObservePendingAge,
			unit: "s",
			description: "Age of the oldest collection still waiting on a rebuild. Climbing past the schedule interval means the scheduled pass has stopped firing, which is the failure a count backstop would otherwise have caught.");
	}

	protected override Task OnStoppingAsync()
	{
		_meter.Dispose();
		return base.OnStoppingAsync();
	}

	protected override string CronExpression => _settings.CurrentValue.RebuildCron;

	protected override TimeSpan JitterWindow => TimeSpan.FromSeconds(Math.Max(0.0, _settings.CurrentValue.RebuildJitterSeconds));

	protected override bool ShouldStart()
	{
		return _settings.CurrentValue.Enabled;
	}

	public override async Task OnRunAsync(CancellationToken cancellationToken)
	{
		if (!_settings.CurrentValue.Enabled)
		{
			return;
		}

		IDataStoreTableService tableService = _provider.GetRequiredService<IDataStoreTableService>();

		// Snapshotted, because rebuilding clears the very counters this enumerates. Also bounds the pass to the work
		// that existed when it started, so a collection landing mid-pass waits for tomorrow rather than extending it.
		List<PendingPartitionMaintenance> pending = new List<PendingPartitionMaintenance>(tableService.GetPendingMaintenance());
		if (pending.Count == 0)
		{
			_logger.LogInformation("Scheduled DataStore maintenance pass found nothing pending");
			return;
		}

		long startTimestamp = Stopwatch.GetTimestamp();
		int rebuilt = 0;
		int reclaimed = 0;
		int deferred = 0;
		int skipped = 0;
		int failed = 0;
		bool cancelled = false;

		foreach (PendingPartitionMaintenance work in pending)
		{
			// Checked per partition rather than per pass. The whole pass is expected to exceed the pod drain budget, so
			// this is what makes a drain cost the partition in flight instead of the rest of the fleet's worth of work -
			// and what stops the pass being shortened for the sake of the drain.
			if (cancellationToken.IsCancellationRequested)
			{
				cancelled = true;
				break;
			}

			try
			{
				PartitionMaintenanceOutcome outcome = await tableService.MaintainPrefixAsync(work.Type, work.Keyspace, work.Prefix, cancellationToken);
				s_outcomes.Add(1, new TagList { { "datastore.table_type", work.Type.ToString() }, { "reason", work.Reasons.ToString() }, { "outcome", outcome.ToString() } });
				switch (outcome)
				{
					case PartitionMaintenanceOutcome.Rebuilt:
						rebuilt++;
						break;
					case PartitionMaintenanceOutcome.Reclaimed:
						reclaimed++;
						break;
					case PartitionMaintenanceOutcome.Deferred:
						deferred++;
						break;
					default:
						skipped++;
						break;
				}
				_logger.LogDebug("Scheduled DataStore maintenance for {Type} {Keyspace} {Prefix} with {Reasons} finished as {Outcome}",
					work.Type, work.Keyspace, work.Prefix, work.Reasons, outcome);
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				cancelled = true;
				break;
			}
			catch (Exception e)
			{
				// A failed partition must not abandon later candidates. Unfinished work remains discoverable
				// for the next pass; resident compaction cannot discharge collected-segment debt.
				failed++;
				s_outcomes.Add(1, new TagList { { "datastore.table_type", work.Type.ToString() }, { "reason", work.Reasons.ToString() }, { "outcome", "failed" } });
				_logger.LogError(e, "Scheduled DataStore maintenance failed for {Type} {Keyspace} {Prefix} with {Reasons}; unfinished work stays pending", work.Type, work.Keyspace, work.Prefix, work.Reasons);
			}
		}

		double elapsedMs = Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds;
		if (cancelled)
		{
			_logger.LogWarning("Scheduled DataStore maintenance pass was cancelled after rebuilding {RebuiltPartitions} and reclaiming {ReclaimedPartitions} of {PendingPartitions} partitions in {ElapsedMs} ms; unfinished work stays pending", rebuilt, reclaimed, pending.Count, elapsedMs);
			return;
		}

		_logger.LogInformation("Scheduled DataStore maintenance pass rebuilt {RebuiltPartitions} and reclaimed {ReclaimedPartitions} of {PendingPartitions} partitions ({SkippedPartitions} skipped, {DeferredPartitions} deferred, {FailedPartitions} failed) in {ElapsedMs} ms", rebuilt, reclaimed, pending.Count, skipped, deferred, failed, elapsedMs);
	}

	private IEnumerable<Measurement<long>> ObservePendingSegments()
	{
		foreach (KeyValuePair<TableType, PendingTotal> total in GetPendingByType())
		{
			yield return new Measurement<long>(total.Value.Segments, new KeyValuePair<string, object?>("datastore.table_type", total.Key.ToString()));
		}
	}

	private IEnumerable<Measurement<double>> ObservePendingAge()
	{
		foreach (KeyValuePair<TableType, PendingTotal> total in GetPendingByType())
		{
			yield return new Measurement<double>(total.Value.OldestAgeSeconds, new KeyValuePair<string, object?>("datastore.table_type", total.Key.ToString()));
		}
	}

	private readonly record struct PendingTotal(long Segments, double OldestAgeSeconds);

	/// <summary>
	/// Pending segment totals and oldest pending age per table type. Every local type is seeded with zero, so a
	/// collection where nothing is pending reports zero rather than dropping the series - a gap reads as "no data",
	/// which is the same shape as the failure these gauges exist to show.
	/// </summary>
	private Dictionary<TableType, PendingTotal> GetPendingByType()
	{
		Dictionary<TableType, PendingTotal> totals = new Dictionary<TableType, PendingTotal>();

		if (!_settings.CurrentValue.Enabled)
		{
			return totals;
		}

		IDataStoreTableService tableService = _provider.GetRequiredService<IDataStoreTableService>();
		foreach (TableType type in tableService.GetLocalTableTypes())
		{
			totals[type] = new PendingTotal(0, 0.0);
		}

		DateTime nowUtc = DateTime.UtcNow;
		foreach (PendingRebuild pending in tableService.GetPendingRebuilds())
		{
			totals.TryGetValue(pending.Type, out PendingTotal total);
			double ageSeconds = (nowUtc - pending.OldestUtc).TotalSeconds;
			totals[pending.Type] = new PendingTotal(total.Segments + pending.Segments, Math.Max(total.OldestAgeSeconds, ageSeconds));
		}

		return totals;
	}
}
