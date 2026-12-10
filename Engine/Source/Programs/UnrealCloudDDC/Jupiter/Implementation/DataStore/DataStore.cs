// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.ComponentModel.DataAnnotations;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using JetBrains.Annotations;
using OpenTelemetry.Trace;

namespace Jupiter.DataStore;

public enum SpeculativeHydrationMode
{
	None,
	AllowList,
	All,
}

public enum SpeculativeHydrationPhase
{
	PreReady,
	PostReady,
}

public class SpeculativeHydrationPartition
{
	public string Namespace { get; set; } = "";
	public string Bucket { get; set; } = "";

	public bool Matches(KeyspaceId keyspace, string bucket)
	{
		return (Namespace == "*" || Namespace.Equals(keyspace.ToString(), StringComparison.Ordinal)) &&
			(Bucket == "*" || Bucket.Equals(bucket, StringComparison.Ordinal));
	}
}

public class SpeculativeHydrationPhaseSettings
{
	public const int MaximumConcurrency = 128;

	public SpeculativeHydrationMode Mode { get; set; }

	[Range(1, MaximumConcurrency)]
	public int MaxConcurrency { get; set; } = Math.Clamp(Environment.ProcessorCount, 1, MaximumConcurrency);

	public List<SpeculativeHydrationPartition> AllowList { get; } = new();

	public bool Selects(KeyspaceId keyspace, string bucket)
	{
		return Mode switch
		{
			SpeculativeHydrationMode.None => false,
			SpeculativeHydrationMode.All => true,
			SpeculativeHydrationMode.AllowList => AllowList.Exists(candidate => candidate.Matches(keyspace, bucket)),
			_ => throw new InvalidOperationException($"Unknown speculative hydration mode {Mode}"),
		};
	}
}

public class SpeculativeHydrationSettings
{
	/// <summary>Restart-time kill switch for speculative Ref hydration in both phases.</summary>
	public bool Enabled { get; set; } = true;

	/// <summary>Ref partitions that must finish hydrating before the process becomes ready.</summary>
	public SpeculativeHydrationPhaseSettings PreReady { get; set; } = new() { Mode = SpeculativeHydrationMode.None };

	/// <summary>Ref partitions hydrated in bounded workers after the process becomes ready.</summary>
	public SpeculativeHydrationPhaseSettings PostReady { get; set; } = new() { Mode = SpeculativeHydrationMode.All };

	public bool IsValid()
	{
		return !Enabled || (IsValid(PreReady) && IsValid(PostReady));
	}

	private static bool IsValid(SpeculativeHydrationPhaseSettings phase)
	{
		if (!Enum.IsDefined(phase.Mode) || phase.MaxConcurrency is < 1 or > SpeculativeHydrationPhaseSettings.MaximumConcurrency ||
			(phase.Mode == SpeculativeHydrationMode.AllowList && phase.AllowList.Count == 0))
		{
			return false;
		}

		HashSet<string> selectors = new(StringComparer.Ordinal);
		foreach (SpeculativeHydrationPartition selector in phase.AllowList)
		{
			if (string.IsNullOrWhiteSpace(selector.Namespace) || string.IsNullOrWhiteSpace(selector.Bucket) ||
				!selectors.Add($"{selector.Namespace}\0{selector.Bucket}"))
			{
				return false;
			}
		}
		return true;
	}
}

/// <summary>Disk staging for compact partition rebuilds; applies consistently to every compact table.</summary>
public class DiskBackedRebuildSettings
{
	/// <summary>Global switch for subsequent rebuilds. Cold hydration and incremental merges are unchanged.</summary>
	public bool Enabled { get; set; } = true;
	/// <summary>Maximum appended bytes per attempt, including overwritten and deleted payloads (default 64 GiB).</summary>
	public long MaxSpoolBytes { get; set; } = 64L * 1024 * 1024 * 1024;
	/// <summary>Process-wide allowance across all active replay spools (default 128 GiB).</summary>
	public long MaxConcurrentSpoolBytes { get; set; } = 128L * 1024 * 1024 * 1024;

	public bool HasValidLimits() => MaxSpoolBytes > 0 && MaxConcurrentSpoolBytes >= MaxSpoolBytes;
}

/// <summary>Restart-selected replacement for Compact partitions.</summary>
public class BlockPartitionSettings
{
	public BlockPayloadPagingSettings PayloadPaging { get; set; } = new();
	public bool Enabled { get; set; }
	/// <summary>Shared maintenance scratch and reader-retained allowance; not a process memory cap.</summary>
	public long MaintenanceBytes { get; set; } = 256L * 1024 * 1024;
	public int MaintenanceConcurrency { get; set; } = 1;
	/// <summary>Per-partition pending payload allowance, including admitted but unpublished writes.</summary>
	public long PendingBytes { get; set; } = 128L * 1024 * 1024;
	public int PendingEntries { get; set; } = 65536;
	public bool HasValidLimits() => MaintenanceBytes >= 16L * 1024 * 1024 && MaintenanceConcurrency > 0
		&& PendingBytes > 0 && PendingBytes < long.MaxValue && PendingEntries > 0 && PayloadPaging.HasValidLimits();
}

public class DataStoreSettings
{
	/// <summary>Tables executed remotely. Empty by default; changing ownership requires restart. ImportReceipt must remain local.</summary>
	public List<TableType> RemoteTables { get; } = new List<TableType>();

	/// <summary>Base HTTP endpoint of the service owning remote tables. Changing it requires restart.</summary>
	public Uri? RemoteEndpoint { get; set; }

	/// <summary>Write versioned Ref mutations. Enable only after all regional readers support the format, and everywhere before enabling DataStore replication.</summary>
	public bool RefMergeWritesEnabled { get; set; } = false;

	/// <summary>Disabled by default; table selection is captured at construction and requires restart.</summary>
	public BlockPartitionSettings BlockPartitions { get; set; } = new();

	public DiskBackedRebuildSettings DiskBackedRebuild { get; set; } = new();

	public string RootDir { get; set; } = "";
	public bool Enabled { get; set; } = false;

	/// <summary>Store Blob replicator checkpoints in DataStore when Enabled is also true. DataStore replicators always use DataStore checkpoints.</summary>
	public bool BlobReplicationCheckpointsEnabled { get; set; } = false;

	/// <summary>Run read-triggered refreshes in hosted workers. Fixed for a partition's lifetime; change with a restart.</summary>
	public bool BackgroundReadRefreshEnabled { get; set; } = false;

	/// <summary>Maximum concurrent background refresh chains. The coalesced backlog is unbounded. Clamped to at least one.</summary>
	public int BackgroundRefreshConcurrency { get; set; } = 8;

	/// <summary>Maximum attempts per admitted refresh. Exhaustion releases the partition; a later read may retry. Clamped to at least one.</summary>
	public int BackgroundRefreshMaxAttempts { get; set; } = 8;

	/// <summary>
	/// Lifetime of value cache, needs to be long enough to cover all pending writes thus should be at least the polling frequency of the DataStoreTableLogService
	/// </summary>
	public double PendingValueTTLSeconds { get; set; } = 60 * 60.0; // 60 minutes

	/// <summary>
	/// Shorten matching Redis recent values to at most five minutes remaining after segment upload and announcement.
	/// Read dynamically. Assumes other pods download and load the segment within the grace period.
	/// </summary>
	public bool RedisValueTTLReductionEnabled { get; set; } = true;

	/// <summary>
	/// Enable to get a dehydration pass that evicts eligible idle Ref partitions from memory. Partitions selected by
	/// either speculative hydration phase are intentionally resident; with the default PostReady All mode, operators
	/// must narrow or disable that phase before any Ref partition is eligible for dehydration.
	/// The per-namespace idle threshold is configured via NamespacePolicy.DehydrationIdleThreshold.
	/// </summary>
	public bool DehydrationEnabled { get; set; } = false;

	/// <summary>
	/// Max number of parallel reconcile tasks to run, defaults to processor count. Set to -1 for no limit.
	/// </summary>
	public int MaxParallelReconcileTasks { get; set; } = Environment.ProcessorCount;

	/// <summary>Selection and concurrency for Ref hydration before and after readiness.</summary>
	public SpeculativeHydrationSettings SpeculativeHydration { get; set; } = new();

	/// <summary>
	/// The compact, pointer-free in memory representation of partitions, which holds far fewer objects than the
	/// dictionary it replaced. On by default - set it to false only to fall back to the dictionary store, which is
	/// also still what any table with a sort key uses.
	/// </summary>
	public bool CompactPartitionsEnabled { get; set; } = true;

	/// <summary>
	/// Upper bound on how many bytes of pending writes a compact partition may hold before it folds them into a
	/// rebuilt snapshot. A fold rewrites the partition's whole payload buffer, so folding after a fixed NUMBER of
	/// writes makes that cost scale with the record size: a partition of 8 KB records folds ~50x more often per byte
	/// written than one of 150 B records, which is what turns a background segment replay into a multi second stall.
	/// Raising this trades a larger (pointer rich) pending set for proportionally fewer whole partition rebuilds.
	/// Zero or less disables the byte bound and restores the pure write count cadence.
	/// </summary>
	public long PartitionMergeDeltaBytesBudget { get; set; } = 512L * 1024 * 1024;

	/// <summary>
	/// Upper bound on how many pending writes a compact partition holds before folding them into a rebuilt snapshot.
	/// This is the limit that binds for small records, where the byte budget never will, and it bounds live object
	/// count rather than memory. Worst case residency is roughly this many entries per partition, so raising it
	/// multiplies the pending set across every resident partition - which for the 256 hashed Blob and Cid prefixes is
	/// the number that matters, not the handful of large Ref partitions. Kept configurable so it can be tuned or put
	/// back without a code change.
	/// </summary>
	public int PartitionMergeMaxEntries { get; set; } = 131072;

	/// <summary>
	/// Floor on how many pending writes a compact partition accumulates before folding them into a rebuilt snapshot.
	/// The cadence otherwise tracks the partition's own record count, so this is what stops a small partition from
	/// folding on nearly every write. Clamped to at least one; the ceiling above is raised to meet it if it is lower.
	/// </summary>
	public int PartitionMergeMinEntries { get; set; } = 4096;

	/// <summary>
	/// How many decoded entries a segment read hands to the replay per bounded channel operation. Clamped by the
	/// reader so that batching cannot raise how many entries are held in flight, only how they are grouped.
	/// </summary>
	public int SegmentReadEntryBatchSize { get; set; } = DataStoreObjectStreamReader.DefaultEntryBatchSize;

	/// <summary>
	/// Open the next log segment and start reading it while the current one is still being replayed, so a segment
	/// boundary does not leave the drive idle. Set to false to replay one segment strictly after another.
	/// </summary>
	public bool SegmentReadAheadEnabled { get; set; } = true;

	/// <summary>
	/// Hold the post garbage collection rebuild back until the scheduled pass at <see cref="RebuildCron"/> instead of
	/// running it on the poll that collected. The trigger is binary - one expired segment out of ~3,000 costs exactly
	/// the same full log replay a thousand would, and nearly half of all collection passes retire a single file - so on
	/// the five minute poll a partition replays its entire log roughly every fifteen minutes.
	///
	/// Set to false to restore that behaviour. Either way the collected count accumulates the same, this only decides
	/// when it discharges, so it is a complete revert rather than a partial one. Garbage collection itself is not
	/// deferred: segments are still deleted on the five minute poll, so disk stays bounded and replay size is unchanged.
	/// </summary>
	public bool DeferRebuildToSchedule { get; set; } = true;

	/// <summary>
	/// When deferred retention rebuilds and resident Block reclamation run, as a standard five field cron expression in the zone named by
	/// <see cref="JupiterSettings.ScheduleTimeZone"/>. So the same expression means the same hour of the working day in
	/// every region and normally does not need overriding per deployment. 
	/// </summary>
	public string RebuildCron { get; set; } = "0 1 * * *";

	/// <summary>
	/// Width of the per-pod random offset applied to <see cref="RebuildCron"/>. A wall clock schedule would otherwise
	/// put every pod in a region on the exact same instant, where the five minute poll spread them out by pod start
	/// time for free. Keep it well below the interval of the expression.
	/// </summary>
	public double RebuildJitterSeconds { get; set; } = 15 * 60.0;
}

public record DataStoreFile(string Path, long Size, DateTime LastModifiedUtc)
{
}

public interface IDataStoreObjectStore
{
	Task PutFileAsync(KeyspaceId keyspace, FileInfo localPath, string remotePath, CancellationToken cancellationToken);
	IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> EnumeratePrefixesAsync(TableType typeName, CancellationToken cancellationToken);
	/// <summary>Discovers replication partitions, optionally restricted to one concrete keyspace, without listing their segments.</summary>
	IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> EnumerateReplicationPrefixesAsync(TableType typeName, KeyspaceId? keyspace, CancellationToken cancellationToken)
		=> throw new NotSupportedException("This object store does not support replication partition discovery.");
	/// <summary>Downloads a file, returning false only if its remote key does not exist.</summary>
	/// <remarks>Missing storage containers and other storage failures must throw.</remarks>
	Task<bool> GetFileAsync(KeyspaceId keyspace, string remotePath, FileInfo localFile, CancellationToken token);
	IAsyncEnumerable<DataStoreFile> EnumerateFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken);
	Task DeleteFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken);
}

/// <summary>
/// Names and the process-lifetime meter used by DataStore telemetry.
/// </summary>
public static class DataStoreTelemetry
{
	/// <summary>
	/// Shared by the meter, the trace source, and the service.name on DataStore spans - BaseStartup keys both
	/// subscriptions off this name.
	/// </summary>
	public const string Name = "DataStore";

	/// <summary>
	/// Tag carrying the operation the measurement belongs to, e.g. "datastore.ref_get".
	/// </summary>
	public const string OperationTagName = "datastore.operation";

	/// <summary>
	/// Shared meter for instruments that do not capture a service instance. Observable callbacks that retain services
	/// must use an owned meter with the same Name and dispose it with the service. BaseStartup subscribes by name,
	/// independently of OTEL_TRACE_DATASTORE_REQUESTS, whenever telemetry is enabled.
	/// </summary>
	public static Meter Meter { get; } = new Meter(Name);

	/// <summary>
	/// Operations that only run as a burst while a process starts, and so cannot be measured by a histogram alone.
	/// Datadog's cumulative-to-delta conversion consumes the first point of every new series; each pod is its own
	/// series, and for these the startup burst IS the whole series, so nothing survives.
	/// Thus to work around that we also publish on the gauges below, which are never diffed.
	/// </summary>
	private static readonly HashSet<string> s_startupOperations = new HashSet<string>(StringComparer.Ordinal)
	{
		"datastore.startup",
		"datastore.hydrate",
		"datastore.reconcileLocalPrefixes",
		"datastore.reconcileRemotePrefixes",
	};

	/// <summary>
	/// Longest duration seen so far on this pod for each startup phase operation. A pod hydrates many partitions at
	/// boot and it is the slowest one that held up serving, so the high water mark is the interesting number rather
	/// than whichever happened to finish last.
	/// </summary>
	private static readonly ConcurrentDictionary<string, double> s_slowestStartupMs = new ConcurrentDictionary<string, double>(StringComparer.Ordinal);

	/// <summary>
	/// Held only to keep the instrument published for the lifetime of the process; the value is produced by the
	/// observe callback, so nothing ever reads this field.
	/// </summary>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Performance", "CA1823:Avoid unused private fields", Justification = "Creating the observable gauge is the point; it is driven by its callback, never read")]
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Style", "IDE0052:Remove unread private members", Justification = "Retained for process-lifetime gauge registration; measurements are supplied by the callback")]
	[UsedImplicitly]
	private static readonly ObservableGauge<double> s_startupDuration = Meter.CreateObservableGauge(
		"datastore.startup.duration",
		ObserveSlowestStartupDurations,
		unit: "ms",
		description: "Longest wall time this pod has spent in a DataStore startup phase operation. Re-reported on every collection, both so the value outlives the export that would erase a startup only series and so it can still be read long after the pod booted.");

	/// <summary>
	/// How many times each startup phase operation has run on this pod. A running total rather than a rate, because a
	/// rate is exactly what cannot survive here - a counter would be diffed away like the histogram was. Take
	/// <c>diff()</c> of this in Datadog if a rate is what you need; the raw total answers the more common question of
	/// how many partitions a pod hydrated to get itself serving.
	/// </summary>
	private static readonly ConcurrentDictionary<string, long> s_startupOperationCounts = new ConcurrentDictionary<string, long>(StringComparer.Ordinal);

	/// <summary>
	/// Held only to keep the instrument published for the lifetime of the process; the value is produced by the
	/// observe callback, so nothing ever reads this field.
	/// </summary>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Performance", "CA1823:Avoid unused private fields", Justification = "Creating the observable gauge is the point; it is driven by its callback, never read")] [UsedImplicitly]
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Style", "IDE0052:Remove unread private members", Justification = "Retained for process-lifetime gauge registration; measurements are supplied by the callback")]
	private static readonly ObservableGauge<long> s_startupCount = Meter.CreateObservableGauge(
		"datastore.startup.count",
		ObserveStartupOperationCounts,
		description: "Number of times this pod has run a DataStore startup phase operation, counted since the process began. A gauge rather than a counter so that a burst confined to process start is not diffed away before it reaches Datadog.");

	private static IEnumerable<Measurement<double>> ObserveSlowestStartupDurations()
	{
		foreach (KeyValuePair<string, double> operation in s_slowestStartupMs)
		{
			yield return new Measurement<double>(operation.Value, new KeyValuePair<string, object?>(OperationTagName, operation.Key));
		}
	}

	private static IEnumerable<Measurement<long>> ObserveStartupOperationCounts()
	{
		foreach (KeyValuePair<string, long> operation in s_startupOperationCounts)
		{
			yield return new Measurement<long>(operation.Value, new KeyValuePair<string, object?>(OperationTagName, operation.Key));
		}
	}

	internal static bool IsStartupOperation(string operationName) => s_startupOperations.Contains(operationName);

	internal static void RecordStartupOperation(string operationName, double elapsedMs)
	{
		s_slowestStartupMs.AddOrUpdate(operationName, elapsedMs, (_, slowest) => Math.Max(slowest, elapsedMs));
		s_startupOperationCounts.AddOrUpdate(operationName, 1L, (_, count) => count + 1L);
	}
}

public static class DataStoreTraceExtensions
{
	private static readonly Tracer s_dataStoreTracer = TracerProvider.Default.GetTracer(DataStoreTelemetry.Name);

	/// <summary>
	/// Duration of every DataStore operation. Throughput comes from this same metric through the count aggregator, a
	/// distribution already carries it, so there is deliberately no separate counter to pay for.
	/// </summary>
	private static readonly Histogram<double> s_operationDuration = DataStoreTelemetry.Meter.CreateHistogram<double>(
		"datastore.operation.duration",
		unit: "ms",
		description: "Wall time of a single DataStore operation.");

	/// <summary>
	/// Opens a scope covering one DataStore operation. The duration metric is always recorded; the span it wraps is only
	/// a real span when the DataStore trace source is subscribed, and a no-op one otherwise.
	/// </summary>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Useful to create from the tracer in case we want to use that context")]
	public static DataStoreOperation BeginDataStoreOperation(this Tracer tracer, string operationName)
	{
		TelemetrySpan span = s_dataStoreTracer.StartActiveSpan(operationName, parentContext: Tracer.CurrentSpan.Context).SetAttribute("type", "db").SetAttribute("operation.name", operationName).SetAttribute("service.name", DataStoreTelemetry.Name);
		return new DataStoreOperation(span, operationName, Stopwatch.GetTimestamp());
	}

	internal static void RecordOperation(string operationName, double elapsedMs)
	{
		s_operationDuration.Record(elapsedMs, new KeyValuePair<string, object?>(DataStoreTelemetry.OperationTagName, operationName));

		// The histogram still records these, as that should work in other OTEL systems that is not Datadog
		if (DataStoreTelemetry.IsStartupOperation(operationName))
		{
			DataStoreTelemetry.RecordStartupOperation(operationName, elapsedMs);
		}
	}
}

/// <summary>
/// Scope covering a single DataStore operation, timing it for <c>datastore.operation.duration</c> and carrying the
/// matching span. Only the operation name is used as a metric tag - keyspace and prefix stay span and log only, a tag
/// per prefix would be thousands of series per table.
/// </summary>
public readonly struct DataStoreOperation : IDisposable
{
	private readonly TelemetrySpan _span;
	private readonly string _operationName;
	private readonly long _startTimestamp;

	internal DataStoreOperation(TelemetrySpan span, string operationName, long startTimestamp)
	{
		_span = span;
		_operationName = operationName;
		_startTimestamp = startTimestamp;
	}

	public DataStoreOperation SetAttribute(string key, string value)
	{
		_span.SetAttribute(key, value);
		return this;
	}

	public DataStoreOperation SetAttribute(string key, long value)
	{
		_span.SetAttribute(key, value);
		return this;
	}

	public DataStoreOperation SetAttribute(string key, bool value)
	{
		_span.SetAttribute(key, value);
		return this;
	}

	public DataStoreOperation SetAttribute(string key, double value)
	{
		_span.SetAttribute(key, value);
		return this;
	}

	public void Dispose()
	{
		DataStoreTraceExtensions.RecordOperation(_operationName, Stopwatch.GetElapsedTime(_startTimestamp).TotalMilliseconds);
		_span.Dispose();
	}
}
