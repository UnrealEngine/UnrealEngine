// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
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

public static class DataStoreTraceExtensions
{
	private static readonly Tracer s_dataStoreTracer = TracerProvider.Default.GetTracer(DataStoreServiceName);

	private const string DataStoreServiceName = "DataStore";

	[System.Diagnostics.CodeAnalysis.SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Useful to create from the tracer in case we want to use that context")]
	public static TelemetrySpan BuildDataStoreSpan(this Tracer tracer, string spanName)
	{
		return s_dataStoreTracer.StartActiveSpan(spanName, parentContext: Tracer.CurrentSpan.Context).SetAttribute("type", "db").SetAttribute("operation.name", spanName).SetAttribute("service.name", DataStoreServiceName);
	}
}
