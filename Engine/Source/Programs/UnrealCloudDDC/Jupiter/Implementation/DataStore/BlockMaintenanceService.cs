// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.DataStore;

internal enum BlockRetryOutcome
{
	Complete,
	More,
	Deferred,
}

/// <summary>Service-owned Block budget, coalesced retry queue and bounded-cardinality diagnostics.</summary>
internal sealed class BlockMaintenanceService : BackgroundService
{
	private readonly Lock _gate = new();
	private readonly Dictionary<object, Work> _work = new();
	private readonly Dictionary<string, string> _engines = new();
	private readonly List<WeakReference<BlockPartitionStore>> _stores = new();
	private int _registrationsSincePrune;
	private readonly ILogger<BlockMaintenanceService> _logger;
	private readonly Meter _meter = new(DataStoreTelemetry.Name);
	private readonly Counter<long> _attempts;
	private readonly Counter<long> _admissions;
	private readonly Counter<long> _denials;
	private long _version;
	private bool _stopping;
	private readonly bool _enabled;
	internal TimeSpan RetryInterval { get; init; } = TimeSpan.FromSeconds(1);
	internal TimeSpan TurnDuration { get; init; } = TimeSpan.FromMilliseconds(100);
	internal BlockMaintenanceBudget Budget { get; }
	private sealed record Work(Func<CancellationToken, Task<BlockRetryOutcome>> Run, long Version, string Table, string Reason, string? Keyspace, string? Prefix, long ReadyAt);

	public BlockMaintenanceService(IOptionsMonitor<DataStoreSettings> settings, ILogger<BlockMaintenanceService> logger)
	{
		BlockPartitionSettings limits = settings.CurrentValue.BlockPartitions;
		// Legacy table construction can override Compact selection and can run without DataStore.Enabled.
		// Every selected Block store must have a running coordinator.
		_enabled = limits.Enabled;
		if (!_enabled)
		{
			limits = new();
		}
		if (!limits.HasValidLimits())
		{
			throw new ArgumentException("Invalid Block maintenance limits.", nameof(settings));
		}
		Budget = new(limits.MaintenanceBytes, limits.MaintenanceConcurrency);
		_logger = logger;
		_attempts = _meter.CreateCounter<long>("datastore.block.retry", description: "Maintenance/replay retry turns by outcome.");
		_denials = _meter.CreateCounter<long>("datastore.block.maintenance.denials");
		_admissions = _meter.CreateCounter<long>("datastore.block.admission", description: "Foreground admission rejections by reason.");
		_meter.CreateObservableGauge("datastore.block.scratch", () => Budget.Usage.ScratchBytes, "By");
		_meter.CreateObservableGauge("datastore.block.retired", () => Budget.Usage.RetiredBytes, "By");
		_meter.CreateObservableGauge("datastore.block.active_work", () => Budget.Usage.Operations);
		_meter.CreateObservableGauge("datastore.block.construction.waiting", () => Budget.WaitingOperations);
		_meter.CreateObservableGauge("datastore.block.backlog", () => PendingWork);
		_meter.CreateObservableGauge("datastore.partition.engine", ObserveEngines);
		Gauge("stores", _ => 1);
		Gauge("pending.bytes", s => s.GetStatistics().PendingBytes, "By");
		Gauge("pending.entries", s => s.GetStatistics().PendingEntries);
		Gauge("reserved.bytes", s => s.GetAdmissionStatistics().ReservedBytes, "By");
		Gauge("reserved.entries", s => s.GetAdmissionStatistics().ReservedEntries);
		Gauge("live.bytes", s => s.GetStatistics().LogicalPayloadBytes, "By");
		Gauge("packed.bytes", s => s.GetStatistics().PackedPayloadBytes, "By");
		Gauge("obsolete.bytes", s => s.GetStatistics().ObsoletePayloadBytes, "By");
		Gauge("metadata.estimated_bytes", s =>
		{
			BlockStoreStatistics statistics = s.GetStatistics();
			return statistics.BlockMetadataBytes + statistics.IndexCapacityBytes + statistics.PendingMetadataBytes;
		}, "By");
		Gauge("handoff.awaiting_capture", s => s.GetStatistics().ReadersAwaitingCapture);
		_meter.CreateObservableGauge("datastore.block.pending.age", ObserveAge, "s");
		_logger.LogInformation("Block maintenance limits: {MaintenanceBytes} bytes, {Concurrency} operations; per partition pending limits {PendingBytes} bytes and {PendingEntries} entries. Limits require restart.",
			limits.MaintenanceBytes, limits.MaintenanceConcurrency, limits.PendingBytes, limits.PendingEntries);
	}

	internal int PendingWork
	{
		get
		{
			lock (_gate)
			{
				return _work.Count;
			}
		}
	}

	internal void Register(BlockPartitionStore store)
	{
		lock (_gate)
		{
			if (++_registrationsSincePrune >= 64)
			{
				_stores.RemoveAll(reference => !reference.TryGetTarget(out _));
				_registrationsSincePrune = 0;
			}
			_stores.Add(new(store));
		}
	}

	internal bool Schedule(object owner, Func<CancellationToken, Task<BlockRetryOutcome>> run, string table, string reason, string? keyspace = null, string? prefix = null)
	{
		lock (_gate)
		{
			if (!_enabled || _stopping)
			{
				return false;
			}
			_work.TryGetValue(owner, out Work? previous);
			_work[owner] = new(run, ++_version, table, reason, keyspace, prefix, previous?.ReadyAt ?? 0);
			return true;
		}
	}

	internal void Forget(object owner)
	{
		lock (_gate)
		{
			_work.Remove(owner);
		}
	}

	internal void RecordDenial(string table) => _denials.Add(1, new KeyValuePair<string, object?>("datastore.table_type", table));

	internal void RecordAdmission(string table, string reason) => _admissions.Add(1,
		new KeyValuePair<string, object?>("datastore.table_type", table), new KeyValuePair<string, object?>("reason", reason));

	protected override async Task ExecuteAsync(CancellationToken stoppingToken)
	{
		if (!_enabled)
		{
			return;
		}
		// Replay resumes at segment boundaries, so canceling it on a short time slice can replay the
		// same prefix forever. One independent replay loop lets it finish while packing stays fair.
		await Task.WhenAll(RunQueueAsync(replay: false, stoppingToken), RunQueueAsync(replay: true, stoppingToken));
	}

	private async Task RunQueueAsync(bool replay, CancellationToken stoppingToken)
	{
		await Task.Yield();
		while (!stoppingToken.IsCancellationRequested)
		{
			await RunPassAsync(replay, stoppingToken);
			bool ready;
			lock (_gate)
			{
				long now = System.Diagnostics.Stopwatch.GetTimestamp();
				ready = _work.Values.Any(work => (work.Reason == "replay") == replay && work.ReadyAt <= now);
			}
			// Successful turns continue immediately; denied or stalled work backs off independently.
			if (!ready)
			{
				await Task.Delay(RetryInterval, stoppingToken);
			}
		}
	}

	internal Task RunPassAsync(CancellationToken token) => RunPassAsync(replay: null, token);

	private async Task RunPassAsync(bool? replay, CancellationToken token)
	{
		KeyValuePair<object, Work>[] candidates;
		lock (_gate)
		{
			long now = System.Diagnostics.Stopwatch.GetTimestamp();
			candidates = _work.Where(pair => pair.Value.ReadyAt <= now && (replay == null || (pair.Value.Reason == "replay") == replay)).ToArray();
		}
		foreach ((object owner, Work work) in candidates)
		{
			token.ThrowIfCancellationRequested();
			lock (_gate)
			{
				if (!_work.TryGetValue(owner, out Work? current) || current.Version != work.Version)
				{
					continue;
				}
			}
			using CancellationTokenSource turn = CancellationTokenSource.CreateLinkedTokenSource(token);
			if (work.Reason != "replay")
			{
				turn.CancelAfter(TurnDuration);
			}
			string outcome = "deferred";
			BlockRetryOutcome result = BlockRetryOutcome.Deferred;
			try
			{
				result = await work.Run(turn.Token);
				outcome = result == BlockRetryOutcome.Complete ? "completed" : result == BlockRetryOutcome.More ? "progress" : "deferred";
			}

			catch (OperationCanceledException) when (!token.IsCancellationRequested)
			{
				outcome = "time_slice";
				// Finite handoffs can still wait indefinitely on a stalled reader. Give the next partition a turn.
			}
			catch (PartitionAdmissionException)
			{
				// Replay preserves its inclusive cursor and retries after packing has made room.
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				outcome = "failed";
				bool pending;
				lock (_gate)
				{
					pending = _work.ContainsKey(owner);
				}
				if (pending)
				{
					_logger.LogWarning(ex, "Block {Reason} retry failed for {Table} {Keyspace} {Prefix}; work remains pending", work.Reason, work.Table, work.Keyspace, work.Prefix);
				}
			}
			finally
			{
				lock (_gate)
				{
					if (_work.TryGetValue(owner, out Work? current))
					{
						if (result == BlockRetryOutcome.Complete && current.Version == work.Version)
						{
							_work.Remove(owner);
						}
						else
						{
							long next = result != BlockRetryOutcome.Deferred ? 0 : System.Diagnostics.Stopwatch.GetTimestamp() + (long)(RetryInterval.TotalSeconds * System.Diagnostics.Stopwatch.Frequency);
							_work[owner] = current with { ReadyAt = next };
						}
					}
				}
				_attempts.Add(1, new System.Diagnostics.TagList
				{
					{ "outcome", outcome }, { "datastore.table_type", work.Table }, { "reason", work.Reason }, { "engine", "Block" },
				});
			}
		}
	}

	private BlockPartitionStore[] Stores()
	{
		lock (_gate)
		{
			_stores.RemoveAll(reference => !reference.TryGetTarget(out _));
			List<BlockPartitionStore> stores = new();
			foreach (WeakReference<BlockPartitionStore> reference in _stores)
			{
				if (reference.TryGetTarget(out BlockPartitionStore? store))
				{
					stores.Add(store);
				}
			}
			return stores.ToArray();
		}
	}

	internal void RecordEngine(string table, string engine)
	{
		lock (_gate)
		{
			_engines[table] = engine;
		}
	}

	private IEnumerable<Measurement<int>> ObserveEngines()
	{
		KeyValuePair<string, string>[] engines;
		lock (_gate)
		{
			engines = _engines.ToArray();
		}
		foreach ((string table, string engine) in engines)
		{
			yield return new(1, new KeyValuePair<string, object?>("datastore.table_type", table), new KeyValuePair<string, object?>("engine", engine));
		}
	}

	private void Gauge(string name, Func<BlockPartitionStore, long> read, string? unit = null) =>
		_meter.CreateObservableGauge("datastore.block." + name, () => Observe(read), unit);

	private IEnumerable<Measurement<long>> Observe(Func<BlockPartitionStore, long> read)
	{
		Dictionary<string, long> totals = new();
		foreach (BlockPartitionStore store in Stores())
		{
			totals.TryGetValue(store.Table, out long total);
			totals[store.Table] = total + read(store);
		}
		foreach ((string table, long value) in totals)
		{
			yield return new(value, new KeyValuePair<string, object?>("datastore.table_type", table));
		}
	}

	private IEnumerable<Measurement<double>> ObserveAge()
	{
		Dictionary<string, double> oldest = new();
		foreach (BlockPartitionStore store in Stores())
		{
			oldest.TryGetValue(store.Table, out double age);
			oldest[store.Table] = Math.Max(age, store.GetAdmissionStatistics().AgeSeconds);
		}
		foreach ((string table, double age) in oldest)
		{
			yield return new(age, new KeyValuePair<string, object?>("datastore.table_type", table));
		}
	}

	public override async Task StopAsync(CancellationToken cancellationToken)
	{
		lock (_gate)
		{
			_stopping = true;
		}
		await base.StopAsync(cancellationToken);
		// A host deadline must not let final log flushing race an executing replay callback.
		if (ExecuteTask != null)
		{
			try
			{
				await ExecuteTask;
			}
			catch (OperationCanceledException)
			{
			}
		}
		lock (_gate)
		{
			_work.Clear();
		}
	}

	public override void Dispose()
	{
		lock (_gate)
		{
			_stopping = true;
			_work.Clear();
		}
		_meter.Dispose();
		base.Dispose();
	}
}
