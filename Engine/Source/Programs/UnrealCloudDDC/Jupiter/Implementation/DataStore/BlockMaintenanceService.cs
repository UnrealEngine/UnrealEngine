// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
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
	BudgetDenied,
	StoreBusy,
	ReaderHandoff,
}

/// <summary>Service-owned Block budget, coalesced retry queue and bounded-cardinality diagnostics.</summary>
internal sealed class BlockMaintenanceService : BackgroundService
{
	private readonly Lock _gate = new();
	private readonly Dictionary<(object Owner, WorkKind Kind), Work> _work = new();
	private readonly LinkedList<Work>[] _ready = [new(), new(), new(), new()];
	private readonly SortedSet<Work>[] _delayed = [new(new ReadyComparer()), new(new ReadyComparer())];
	private readonly SemaphoreSlim[] _wake = [new(0, 1), new(0, 1)];
	// Opportunities, not wall-clock shares. Empty classes lose their unused opportunities.
	private static readonly int[] s_cycle = [0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2];
	private int _nextClass;
	private long _sequence;
	private readonly Histogram<double> _queueWait;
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
	internal TimeSpan ReaderHandoffWaitLimit { get; init; } = TimeSpan.FromMilliseconds(100);
	internal BlockMaintenanceBudget Budget { get; }
	private enum WorkKind { Packing, Reclamation, Replay }

	private sealed class Work(object owner, WorkKind kind, long sequence)
	{
		internal object Owner { get; } = owner;
		internal WorkKind Kind { get; } = kind;
		internal long Sequence { get; } = sequence;
		internal Func<CancellationToken, Task<BlockRetryOutcome>> Run = null!;
		internal string Table = "", Reason = "";
		internal string? Keyspace, Prefix;
		internal long Version, RunningVersion, ReadyAt, QueuedAt = Stopwatch.GetTimestamp();
		internal int Class;
		internal LinkedListNode<Work>? Node;
		internal int Dispatcher => Kind == WorkKind.Replay ? 1 : 0;
	}

	private sealed class ReadyComparer : IComparer<Work>
	{
		public int Compare(Work? x, Work? y)
		{
			int ready = x!.ReadyAt.CompareTo(y!.ReadyAt);
			return ready != 0 ? ready : x.Sequence.CompareTo(y.Sequence);
		}
	}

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
		// Nonblocking packing must not be excluded by queued construction reservations.
		Budget = new(limits.MaintenanceBytes, limits.MaintenanceConcurrency, useFifoAdmission: false);
		_logger = logger;
		_queueWait = _meter.CreateHistogram<double>("datastore.block.queue.wait", "s");
		_meter.CreateObservableGauge("datastore.block.queue.items", ObserveQueue);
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
		_logger.LogInformation("Block maintenance limits: {MaintenanceBytes} bytes, {Concurrency} operations; FIFO admission {UseFifoAdmission}; per partition pending limits {PendingBytes} bytes and {PendingEntries} entries. Limits require restart.",
			limits.MaintenanceBytes, limits.MaintenanceConcurrency, Budget.UseFifoAdmission, limits.PendingBytes, limits.PendingEntries);
	}

	internal int PendingWork
	{
		get
		{
			lock (_gate)
			{
				return _work.Keys.Select(key => key.Owner).Distinct().Count();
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

	internal bool SchedulePacking(object owner, Func<CancellationToken, Task<BlockRetryOutcome>> run, bool pressure, string table, string? keyspace = null, string? prefix = null) =>
		Schedule(owner, WorkKind.Packing, run, pressure ? 0 : 1, table, keyspace, prefix);

	internal bool ScheduleReclamation(object owner, Func<CancellationToken, Task<BlockRetryOutcome>> run, string table, string? keyspace = null, string? prefix = null) =>
		Schedule(owner, WorkKind.Reclamation, run, 2, table, keyspace, prefix);

	internal bool ScheduleReplay(object owner, Func<CancellationToken, Task<BlockRetryOutcome>> run, string table, string? keyspace = null, string? prefix = null) =>
		Schedule(owner, WorkKind.Replay, run, 3, table, keyspace, prefix);

	private bool Schedule(object owner, WorkKind kind, Func<CancellationToken, Task<BlockRetryOutcome>> run, int workClass, string table, string? keyspace, string? prefix)
	{
		lock (_gate)
		{
			if (!_enabled || _stopping)
			{
				return false;
			}
			if (!_work.TryGetValue((owner, kind), out Work? work))
			{
				work = new(owner, kind, ++_sequence) { Class = workClass };
				_work.Add((owner, kind), work);
				Enqueue(work);
			}
			if (work.RunningVersion != 0 && work.Version == work.RunningVersion)
			{
				work.QueuedAt = Stopwatch.GetTimestamp();
			}
			SetClass(work, workClass);
			work.Run = run;
			work.Version = ++_version;
			work.Table = table;
			work.Reason = kind == WorkKind.Replay ? "replay" : kind == WorkKind.Packing ? "packing" : "reclamation";
			work.Keyspace = keyspace;
			work.Prefix = prefix;
			Wake(work.Dispatcher);
			return true;
		}
	}

	internal void SetPackingPressure(object owner, bool pressure)
	{
		lock (_gate)
		{
			if (_work.TryGetValue((owner, WorkKind.Packing), out Work? work))
			{
				SetClass(work, pressure ? 0 : 1);
				Wake(0);
			}
		}
	}

	private void SetClass(Work work, int workClass)
	{
		if (work.Class != workClass)
		{
			if (work.Node != null)
			{
				_ready[work.Class].Remove(work.Node);
				work.Node = _ready[workClass].AddLast(work);
			}
			work.Class = workClass;
		}
	}

	private void Enqueue(Work work)
	{
		if (work.ReadyAt > Stopwatch.GetTimestamp())
		{
			_delayed[work.Dispatcher].Add(work);
		}
		else
		{
			work.Node = _ready[work.Class].AddLast(work);
		}
	}

	// All wake/node changes are serialized by _gate. Signals coalesce without a task per owner.
	private void Wake(int dispatcher)
	{
		if (_wake[dispatcher].CurrentCount == 0)
		{
			_wake[dispatcher].Release();
		}
	}

	internal void Forget(object owner)
	{
		lock (_gate)
		{
			foreach (WorkKind kind in Enum.GetValues<WorkKind>())
			{
				if (_work.Remove((owner, kind), out Work? work))
				{
					if (work.Node != null)
					{
						_ready[work.Class].Remove(work.Node);
					}
					_delayed[work.Dispatcher].Remove(work);
					Wake(work.Dispatcher);
				}
			}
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
		int dispatcher = replay ? 1 : 0;
		while (!stoppingToken.IsCancellationRequested)
		{
			if (await RunNextAsync(replay, stoppingToken))
			{
				continue;
			}
			TimeSpan delay;
			lock (_gate)
			{
				Work? next = _delayed[dispatcher].Min;
				delay = next == null ? Timeout.InfiniteTimeSpan : TimeSpan.FromSeconds(Math.Max(0, (double)(next.ReadyAt - Stopwatch.GetTimestamp()) / Stopwatch.Frequency));
			}
			await _wake[dispatcher].WaitAsync(delay, stoppingToken);
		}
	}

	// Bounded test helper. Production always selects afresh after a single operation.
	internal async Task RunPassAsync(CancellationToken token)
	{
		int count;
		lock (_gate)
		{
			count = _work.Count;
		}
		for (int i = 0; i < count; i++)
		{
			if (!await RunNextAsync(false, token) && !await RunNextAsync(true, token))
			{
				break;
			}
		}
	}

	private Work? Select(bool replay)
	{
		SortedSet<Work> delayed = _delayed[replay ? 1 : 0];
		long now = Stopwatch.GetTimestamp();
		while (delayed.Min is Work due && due.ReadyAt <= now)
		{
			delayed.Remove(due);
			due.Node = _ready[due.Class].AddLast(due);
		}
		int selected = 3;
		if (!replay)
		{
			selected = -1;
			for (int i = 0; i < s_cycle.Length; i++)
			{
				int candidate = s_cycle[_nextClass];
				_nextClass = (_nextClass + 1) % s_cycle.Length;
				if (_ready[candidate].Count > 0)
				{
					selected = candidate;
					break;
				}
			}
		}
		if (selected < 0 || _ready[selected].First == null)
		{
			return null;
		}
		Work work = _ready[selected].First!.Value;
		_ready[selected].RemoveFirst();
		work.Node = null;
		work.RunningVersion = work.Version;
		return work;
	}

	internal async Task<bool> RunNextAsync(bool replay, CancellationToken token)
	{
		token.ThrowIfCancellationRequested();
		Work? work;
		long version, queuedAt;
		int workClass;
		Func<CancellationToken, Task<BlockRetryOutcome>> run;
		lock (_gate)
		{
			work = _stopping ? null : Select(replay);
			if (work == null)
			{
				return false;
			}
			version = work.Version;
			run = work.Run;
			queuedAt = work.QueuedAt;
			workClass = work.Class;
		}
		string outcome = "deferred";
		BlockRetryOutcome result = BlockRetryOutcome.Deferred;
		try
		{
			_queueWait.Record(Stopwatch.GetElapsedTime(queuedAt).TotalSeconds, new KeyValuePair<string, object?>("work_class", ClassName(workClass)), new KeyValuePair<string, object?>("datastore.table_type", work.Table));
			// Only actual cancellation interrupts copying. Reader handoffs enforce their own wait limit.
			result = await run(token);
			outcome = result switch
			{
				BlockRetryOutcome.Complete => "completed",
				BlockRetryOutcome.More => "progress",
				BlockRetryOutcome.BudgetDenied => "budget",
				BlockRetryOutcome.StoreBusy => "store_busy",
				BlockRetryOutcome.ReaderHandoff => "reader_handoff",
				_ => "deferred",
			};
		}
		catch (OperationCanceledException)
		{
			outcome = "canceled";
			throw;
		}
		catch (PartitionAdmissionException)
		{
			// Replay preserves its inclusive cursor and retries after packing has made room.
		}
		catch (Exception ex)
		{
			outcome = "failed";
			bool pending;
			lock (_gate)
			{
				pending = _work.TryGetValue((work.Owner, work.Kind), out Work? current) && ReferenceEquals(current, work);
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
				// Identity fences Forget + re-register; version fences rescheduling a running intent.
				if (_work.TryGetValue((work.Owner, work.Kind), out Work? current) && ReferenceEquals(current, work))
				{
					work.RunningVersion = 0;
					if (result == BlockRetryOutcome.Complete && work.Version == version)
					{
						_work.Remove((work.Owner, work.Kind));
					}
					else
					{
						work.ReadyAt = result is BlockRetryOutcome.Complete or BlockRetryOutcome.More ? 0 : Stopwatch.GetTimestamp() + (long)(RetryInterval.TotalSeconds * Stopwatch.Frequency);
						if (work.Version == version)
						{
							work.QueuedAt = Stopwatch.GetTimestamp();
						}
						Enqueue(work);
						Wake(work.Dispatcher);
					}
				}
			}
			_attempts.Add(1, new TagList
			{
				{ "outcome", outcome }, { "datastore.table_type", work.Table }, { "reason", work.Reason }, { "engine", "Block" }, { "work_class", ClassName(workClass) },
			});
		}
		return true;
	}

	private static string ClassName(int workClass) => workClass switch { 0 => "pressure_packing", 1 => "packing", 2 => "reclamation", _ => "replay" };

	private IEnumerable<Measurement<int>> ObserveQueue()
	{
		List<Measurement<int>> measurements = new();
		lock (_gate)
		{
			for (int i = 0; i < _ready.Length; i++)
			{
				measurements.Add(new(_ready[i].Count, new KeyValuePair<string, object?>("work_class", ClassName(i)), new KeyValuePair<string, object?>("state", "ready")));
				int delayed = _delayed[i == 3 ? 1 : 0].Count(work => work.Class == i);
				measurements.Add(new(delayed, new KeyValuePair<string, object?>("work_class", ClassName(i)), new KeyValuePair<string, object?>("state", "delayed")));
			}
		}
		return measurements;
	}

	private void ClearQueue()
	{
		_work.Clear();
		foreach (LinkedList<Work> ready in _ready)
		{
			ready.Clear();
		}
		foreach (SortedSet<Work> delayed in _delayed)
		{
			delayed.Clear();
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
			ClearQueue();
		}
	}

	public override void Dispose()
	{
		lock (_gate)
		{
			_stopping = true;
			ClearQueue();
		}
		base.Dispose();
		_meter.Dispose();
		foreach (SemaphoreSlim wake in _wake)
		{
			wake.Dispose();
		}
	}
}
