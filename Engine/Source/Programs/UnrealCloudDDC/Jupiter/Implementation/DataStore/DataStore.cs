// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using OpenTelemetry.Trace;

namespace Jupiter.DataStore;

public class DataStoreSettings
{
	public string RootDir { get; set; } = "";
	public bool Enabled { get; set; } = false;
	/// <summary>
	/// Lifetime of value cache, needs to be long enough to cover all pending writes thus should be at least the polling frequency of the DataStoreTableLogService
	/// </summary>
	public double PendingValueTTLSeconds { get; set; } = 60 * 60.0; // 60 minutes

	/// <summary>
	/// Enable to get a dehydration pass that evicts idle Ref partitions from memory.
	/// The per-namespace idle threshold is configured via NamespacePolicy.DehydrationIdleThreshold.
	/// </summary>
	public bool DehydrationEnabled { get; set; } = false;

	/// <summary>
	/// Max number of parallel reconcile tasks to run, defaults to processor count. Set to -1 for no limit.
	/// </summary>
	public int MaxParallelReconcileTasks { get; set; } = Environment.ProcessorCount;

	/// <summary>
	/// Enables speculative startup hydration. Per-namespace opt-in is
	/// NamespacePolicy.SpeculativelyHydrateOnStartup; set this to false to disable it everywhere without
	/// touching namespace policies.
	/// </summary>
	public bool SpeculativeHydrationEnabled { get; set; } = true;

	/// <summary>
	/// Max number of partitions hydrated concurrently during the startup reconcile, which is what bounds peak startup
	/// memory - MaxParallelReconcileTasks bounds the reconcile only, never the hydrations it starts. Defaults to
	/// processor count; any value of zero or less means no limit.
	/// </summary>
	public int MaxParallelHydrationTasks { get; set; } = Environment.ProcessorCount;

	/// <summary>
	/// Enable to use the new more compact in memory representation of partitions which uses much fewer objects
	/// </summary>
	public bool CompactPartitionsEnabled { get; set; } = false;

	/// <summary>
	/// How many decoded entries a segment read hands to the replay per bounded channel operation. Clamped by the
	/// reader so that batching cannot raise how many entries are held in flight, only how they are grouped.
	/// </summary>
	public int SegmentReadEntryBatchSize { get; set; } = DataStoreObjectStreamReader.DefaultEntryBatchSize;
}

public record DataStoreFile(string Path, long Size, DateTime LastModifiedUtc)
{
}

public interface IDataStoreObjectStore
{
	Task PutFileAsync(KeyspaceId keyspace, FileInfo localPath, string remotePath, CancellationToken cancellationToken);
	IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> EnumeratePrefixesAsync(TableType typeName, CancellationToken cancellationToken);
	Task<bool> GetFileAsync(KeyspaceId keyspace, string remotePath, FileInfo localFile, CancellationToken token);
	IAsyncEnumerable<DataStoreFile> EnumerateFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken);
	Task DeleteFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken);
}

/// <summary>
/// Names and the meter shared by all DataStore telemetry.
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
	/// Every datastore.* instrument is created from this meter, which BaseStartup subscribes unconditionally - so the
	/// metrics are always exported, unlike the trace source of the same name that OTEL_TRACE_DATASTORE_REQUESTS gates
	/// because per operation spans are far too expensive to leave on at our volume. Keeping every instrument on the one
	/// meter is what makes that guarantee checkable in a single place, rather than something each call site can get
	/// wrong by reaching for the injected Meter instead.
	/// </summary>
	public static Meter Meter { get; } = new Meter(Name);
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
