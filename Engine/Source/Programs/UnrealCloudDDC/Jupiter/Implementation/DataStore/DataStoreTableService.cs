// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;

namespace Jupiter.DataStore;

public enum TableType
{
	Blob, Ref, Cid, ImportReceipt
}

/// <summary>
/// One partition that has had segments garbage collected out from under it since it last rebuilt, so its resident
/// state still holds records whose backing segments are gone.
/// </summary>
public readonly record struct PendingRebuild(TableType Type, KeyspaceId Keyspace, string Prefix, int Segments, DateTime OldestUtc);

/// <summary>Independent reasons a resident partition needs scheduled work.</summary>
[Flags]
public enum PartitionMaintenanceReason
{
	None = 0,
	Retention = 1,
	BlockReclamation = 2,
}

/// <summary>A candidate snapshot; the partition rechecks its work before starting.</summary>
public readonly record struct PendingPartitionMaintenance(TableType Type, KeyspaceId Keyspace, string Prefix, PartitionMaintenanceReason Reasons);

public enum PartitionMaintenanceOutcome
{
	Skipped,
	Rebuilt,
	Reclaimed,
	Deferred,
}

public interface IDataStoreTableService
{
	/// <summary>
	/// Returns a table instance given its type that derived from IDataStoreTableObject 
	/// </summary>
	DataStoreTable<T> GetTableByType<T>() where T : struct, IDataStoreTableObject<T>;

	/// <summary>Whether the registered record type supports merge imports.</summary>
	bool SupportsMerging(TableType type);

	/// <summary>Decode and merge an imported record through its registered table and normal regional log.</summary>
	Task<bool> MergeAsync(TableType type, KeyspaceId keyspace, string prefix, DataStorePartitionKey key, byte[] payload, CancellationToken token);

	/// <summary>
	/// Returns all known table types
	/// </summary>
	IEnumerable<TableType> GetTableTypes();

	/// <summary>
	/// Runs garbage collection on table logs, this deletes old log segments that are no longer valid and records that the
	/// impacted prefix owes a rebuild. The rebuild itself is run by <see cref="RebuildPrefixIfPendingAsync"/> on a
	/// schedule, unless <see cref="DataStoreSettings.DeferRebuildToSchedule"/> is off.
	/// </summary>
	Task RunGarbageCollectionAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken);

	/// <summary>
	/// Rebuilds the given partition if garbage collection has retired segments it still references. Returns true if a
	/// rebuild published.
	/// </summary>
	Task<bool> RebuildPrefixIfPendingAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken);

	/// <summary>
	/// Every partition across every table that currently owes a rebuild.
	/// </summary>
	IEnumerable<PendingRebuild> GetPendingRebuilds();

	/// <summary>Resident reclamation and pending retention work, without hydrating or creating partitions.</summary>
	IEnumerable<PendingPartitionMaintenance> GetPendingMaintenance();

	/// <summary>Runs retention replay or resident reclamation, serialized with other partition maintenance.</summary>
	Task<PartitionMaintenanceOutcome> MaintainPrefixAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken);

	/// <summary>
	/// Completely hydrate a prefix reading all log entries again
	/// </summary>
	/// <returns></returns>
	Task HydratePrefixAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken);

	/// <summary>
	/// Hydrate the prefix incrementally (only hydrate from were it was last)
	/// </summary>
	Task IncrementallyHydratePrefixAsync(TableType type, KeyspaceId keyspace, string prefix, DataStoreSegmentId segmentId, CancellationToken cancellationToken);

	/// <summary>
	/// Dehydrates (evicts from memory) the given partition if it has been idle for at least <paramref name="idleThreshold"/>. Returns true if it was dehydrated.
	/// </summary>
	Task<bool> DehydratePrefixIfIdleAsync(TableType type, KeyspaceId keyspace, string prefix, TimeSpan idleThreshold, CancellationToken cancellationToken);

	/// <summary>
	/// Returns true if the given partition currently has its contents resident in memory. Primarily intended for testing/observability.
	/// </summary>
	bool IsPrefixHydrated(TableType type, KeyspaceId keyspace, string prefix);
}

public class DataStoreTableService : IDataStoreTableService
{
	private readonly IServiceProvider _provider;
	private readonly Tracer _tracer;
	private readonly ILogger<DataStoreTableService> _logger;
	private readonly ConcurrentDictionary<TableType, IDataStoreMergeTable> _tables = new ConcurrentDictionary<TableType, IDataStoreMergeTable>();
	private readonly ConcurrentDictionary<string, TableType> _typeToName = new ConcurrentDictionary<string, TableType>();

	private readonly DataStoreTable<DataStoreBlobRecord> _blobTable;
	private IReferenceResolver? _referenceResolver = null;
	private IBlobService? _blobService = null;

	public DataStoreTableService(IServiceProvider provider)
	{
		_provider = provider;
		_tracer = provider.GetRequiredService<Tracer>();
		_logger = provider.GetRequiredService<ILogger<DataStoreTableService>>();

		// define the schema
		_blobTable = AddTableOfType<DataStoreBlobRecord>(TableType.Blob);
		AddTableOfType<DataStoreCidRecord>(TableType.Cid);
		AddTableOfType<DataStoreImportReceipt>(TableType.ImportReceipt);
		AddTableOfType<DataStoreRefRecord>(TableType.Ref, OnRefWrittenAsync);
	}

	private async Task OnRefWrittenAsync(KeyspaceId keyspace, string prefix, DataStoreRefRecord record)
	{
		DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.process_dependencies")
			.SetAttribute("type", TableType.Ref.ToString())
			.SetAttribute("keyspace", keyspace.ToString())
			.SetAttribute("prefix", prefix)
			.SetAttribute("inline_payload", record.Blob.Length != 0);
		long startTimestamp = Stopwatch.GetTimestamp();
		int payloadBytes = record.Blob.Length;
		long referencedBlobCount = 0;
		string outcome = "error";
		try
		{
			bool onRequestPath = _provider.GetService<DataStoreRefreshService>()?.IsExecuting != true;
			NamespaceId ns = keyspace.ToNamespaceId();
			CbObject cb;
			if (record.Blob.Length == 0)
			{
				_blobService ??= _provider.GetRequiredService<IBlobService>();
				await using BlobContents blobContents = await _blobService.GetObjectAsync(ns, BlobId.FromIoHash(record.BlobHash));

				byte[] b = await blobContents.Stream.ReadAllBytesAsync();
				payloadBytes = b.Length;
				cb = new CbObject(b);
			}
			else
			{
				cb = new CbObject(record.Blob);
			}

			_referenceResolver ??= _provider.GetRequiredService<IReferenceResolver>();

			ReferenceResolutionCollector collector = new();
			await foreach (ReferenceResolutionItem item in _referenceResolver.ResolveReferencesAsync(ns, cb))
			{
				if (item.Kind == ReferenceResolutionKind.FoundBlob)
				{
					BlobId blobId = item.Blob;
					referencedBlobCount++;
					await _blobTable.EnsureRefreshAsync(keyspace, DataStoreBlobIndex.CalculatePrefix(blobId), DataStoreBlobRecord.GetPartitionKey(blobId), CancellationToken.None, onRequestPath);
				}
				else
				{
					collector.Add(item);
				}
			}
			// Preserve the existing best-effort policy: only incomplete traversal is reported as partial.
			outcome = collector.ToSummary().HasTraversalFailures ? "partial" : "success";
		}
		finally
		{
			scope.SetAttribute("payload_bytes", payloadBytes)
				.SetAttribute("referenced_blob_count", referencedBlobCount)
				.SetAttribute("outcome", outcome);
			scope.Dispose();
			double elapsedMs = Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds;
			// Work counts describe the complete traversal (including repeats), not distinct dependencies.
			if (elapsedMs >= 1000 && Random.Shared.Next(10) == 0)
			{
				_logger.LogInformation("Slow DataStore dependency processing for {Keyspace}/{Prefix}: {ElapsedMs} ms, {PayloadBytes} payload bytes, {ReferencedBlobCount} referenced blobs, {Outcome} (sample rate {SampleRate})",
					keyspace, prefix, elapsedMs, payloadBytes, referencedBlobCount, outcome, 0.1);
			}
		}
	}

	public async Task HydratePrefixAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		switch (type)
		{
			case TableType.Ref:
				await HydrateTableByTypeAsync<DataStoreRefRecord>(keyspace, prefix, cancellationToken);
				break;
			case TableType.Blob:
				await HydrateTableByTypeAsync<DataStoreBlobRecord>(keyspace, prefix, cancellationToken);
				break;
			case TableType.Cid:
				await HydrateTableByTypeAsync<DataStoreCidRecord>(keyspace, prefix, cancellationToken);
				break;
			case TableType.ImportReceipt:
				await HydrateTableByTypeAsync<DataStoreImportReceipt>(keyspace, prefix, cancellationToken);
				break;
			default:
				throw new NotImplementedException($"Unknown table type {type}");
		}
	}

	public async Task IncrementallyHydratePrefixAsync(TableType type, KeyspaceId keyspace, string prefix, DataStoreSegmentId segmentId, CancellationToken cancellationToken)
	{
		switch (type)
		{
			case TableType.Ref:
				await IncrementallyHydrateTableByTypeAsync<DataStoreRefRecord>(keyspace, prefix, segmentId, cancellationToken);
				break;
			case TableType.Blob:
				await IncrementallyHydrateTableByTypeAsync<DataStoreBlobRecord>(keyspace, prefix, segmentId, cancellationToken);
				break;
			case TableType.Cid:
				await IncrementallyHydrateTableByTypeAsync<DataStoreCidRecord>(keyspace, prefix, segmentId, cancellationToken);
				break;
			case TableType.ImportReceipt:
				await IncrementallyHydrateTableByTypeAsync<DataStoreImportReceipt>(keyspace, prefix, segmentId, cancellationToken);
				break;
			default:
				throw new NotImplementedException($"Unknown table type {type}");
		}
	}

	private DataStoreTable<T> AddTableOfType<T>(TableType key, Func<KeyspaceId, string, T, Task>? onRecordUpdated = null) where T : struct, IDataStoreTableObject<T>
	{
		DataStoreTable<T> table = new DataStoreTable<T>(_provider, key, onRecordUpdated);
		string typeName = typeof(T).Name;
		if (!_tables.TryAdd(key, table))
		{
			throw new Exception($"Table with key {key} already added");
		}

		if (!_typeToName.TryAdd(typeName, key))
		{
			throw new Exception($"Table with type {typeName} already added");
		}

		return table;
	}

	private Task HydrateTableByTypeAsync<T>(KeyspaceId keyspace, string prefix, CancellationToken cancellationToken) where T : struct, IDataStoreTableObject<T>
	{
		DataStoreTable<T> table = GetTableByType<T>();
		return table.HydratePrefixAsync(keyspace, prefix, cancellationToken);
	}

	private Task IncrementallyHydrateTableByTypeAsync<T>(KeyspaceId keyspace, string prefix, DataStoreSegmentId segmentId, CancellationToken cancellationToken) where T : struct, IDataStoreTableObject<T>
	{
		DataStoreTable<T> table = GetTableByType<T>();
		return table.IncrementallyHydrateTableByTypeAsync(keyspace, prefix, segmentId, cancellationToken);
	}

	public DataStoreTable<T> GetTableByType<T>() where T : struct, IDataStoreTableObject<T>
	{
		string typeName = typeof(T).Name;
		if (_typeToName.TryGetValue(typeName, out TableType tableName))
		{
			if (_tables.TryGetValue(tableName, out IDataStoreMergeTable? o))
			{
				if (o is DataStoreTable<T> table)
				{
					return table;
				}
			
				throw new InvalidCastException($"Table {tableName} not convertible to type {typeName}");
			}
		}

		throw new Exception($"Failed to find table of type {typeName}");
	}

	public async Task RunGarbageCollectionAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		Task GcTableByTypeAsync<T>(KeyspaceId k, string p, CancellationToken ct) where T : struct, IDataStoreTableObject<T>
		{
			DataStoreTable<T> table = GetTableByType<T>();
			return table.RunGarbageCollectionAsync(k, p, ct);
		}

		switch (type)
		{
			case TableType.Ref:
				await GcTableByTypeAsync<DataStoreRefRecord>(keyspace, prefix, cancellationToken);
				break;
			case TableType.Blob:
				await GcTableByTypeAsync<DataStoreBlobRecord>(keyspace, prefix, cancellationToken);
				break;
			case TableType.Cid:
				await GcTableByTypeAsync<DataStoreCidRecord>(keyspace, prefix, cancellationToken);
				break;
			case TableType.ImportReceipt:
				await GcTableByTypeAsync<DataStoreImportReceipt>(keyspace, prefix, cancellationToken);
				break;
			default:
				throw new NotImplementedException($"Unknown table type {type}");
		}
	}

	public async Task<bool> RebuildPrefixIfPendingAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		Task<bool> RebuildTableByTypeAsync<T>(KeyspaceId k, string p, CancellationToken ct) where T : struct, IDataStoreTableObject<T>
		{
			DataStoreTable<T> table = GetTableByType<T>();
			return table.RebuildPrefixIfPendingAsync(k, p, ct);
		}

		switch (type)
		{
			case TableType.Ref:
				return await RebuildTableByTypeAsync<DataStoreRefRecord>(keyspace, prefix, cancellationToken);
			case TableType.Blob:
				return await RebuildTableByTypeAsync<DataStoreBlobRecord>(keyspace, prefix, cancellationToken);
			case TableType.Cid:
				return await RebuildTableByTypeAsync<DataStoreCidRecord>(keyspace, prefix, cancellationToken);
			case TableType.ImportReceipt:
				return await RebuildTableByTypeAsync<DataStoreImportReceipt>(keyspace, prefix, cancellationToken);
			default:
				throw new NotImplementedException($"Unknown table type {type}");
		}
	}

	public IEnumerable<PendingRebuild> GetPendingRebuilds()
	{
		foreach (PendingRebuild pending in GetTableByType<DataStoreRefRecord>().GetPendingRebuilds())
		{
			yield return pending;
		}

		foreach (PendingRebuild pending in GetTableByType<DataStoreBlobRecord>().GetPendingRebuilds())
		{
			yield return pending;
		}

		foreach (PendingRebuild pending in GetTableByType<DataStoreCidRecord>().GetPendingRebuilds())
		{
			yield return pending;
		}
		foreach (PendingRebuild pending in GetTableByType<DataStoreImportReceipt>().GetPendingRebuilds())
		{
			yield return pending;
		}
	}

	public IEnumerable<PendingPartitionMaintenance> GetPendingMaintenance()
	{
		foreach (PendingPartitionMaintenance pending in GetTableByType<DataStoreRefRecord>().GetPendingMaintenance())
		{
			yield return pending;
		}
		foreach (PendingPartitionMaintenance pending in GetTableByType<DataStoreBlobRecord>().GetPendingMaintenance())
		{
			yield return pending;
		}
		foreach (PendingPartitionMaintenance pending in GetTableByType<DataStoreCidRecord>().GetPendingMaintenance())
		{
			yield return pending;
		}
		foreach (PendingPartitionMaintenance pending in GetTableByType<DataStoreImportReceipt>().GetPendingMaintenance())
		{
			yield return pending;
		}
	}

	public Task<PartitionMaintenanceOutcome> MaintainPrefixAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		switch (type)
		{
			case TableType.Ref:
				return GetTableByType<DataStoreRefRecord>().MaintainPrefixAsync(keyspace, prefix, cancellationToken);
			case TableType.Blob:
				return GetTableByType<DataStoreBlobRecord>().MaintainPrefixAsync(keyspace, prefix, cancellationToken);
			case TableType.Cid:
				return GetTableByType<DataStoreCidRecord>().MaintainPrefixAsync(keyspace, prefix, cancellationToken);
			case TableType.ImportReceipt:
				return GetTableByType<DataStoreImportReceipt>().MaintainPrefixAsync(keyspace, prefix, cancellationToken);
			default:
				throw new NotImplementedException($"Unknown table type {type}");
		}
	}

	public async Task<bool> DehydratePrefixIfIdleAsync(TableType type, KeyspaceId keyspace, string prefix, TimeSpan idleThreshold, CancellationToken cancellationToken)
	{
		Task<bool> DehydrateTableByTypeAsync<T>(KeyspaceId k, string p, CancellationToken ct) where T : struct, IDataStoreTableObject<T>
		{
			DataStoreTable<T> table = GetTableByType<T>();
			return table.DehydratePrefixIfIdleAsync(k, p, idleThreshold, ct);
		}

		switch (type)
		{
			case TableType.Ref:
				return await DehydrateTableByTypeAsync<DataStoreRefRecord>(keyspace, prefix, cancellationToken);
			case TableType.Blob:
				return await DehydrateTableByTypeAsync<DataStoreBlobRecord>(keyspace, prefix, cancellationToken);
			case TableType.Cid:
				return await DehydrateTableByTypeAsync<DataStoreCidRecord>(keyspace, prefix, cancellationToken);
			case TableType.ImportReceipt:
				return await DehydrateTableByTypeAsync<DataStoreImportReceipt>(keyspace, prefix, cancellationToken);
			default:
				throw new NotImplementedException($"Unknown table type {type}");
		}
	}

	public bool IsPrefixHydrated(TableType type, KeyspaceId keyspace, string prefix)
	{
		switch (type)
		{
			case TableType.Ref:
				return GetTableByType<DataStoreRefRecord>().IsPrefixHydrated(keyspace, prefix);
			case TableType.Blob:
				return GetTableByType<DataStoreBlobRecord>().IsPrefixHydrated(keyspace, prefix);
			case TableType.Cid:
				return GetTableByType<DataStoreCidRecord>().IsPrefixHydrated(keyspace, prefix);
			case TableType.ImportReceipt:
				return GetTableByType<DataStoreImportReceipt>().IsPrefixHydrated(keyspace, prefix);
			default:
				throw new NotImplementedException($"Unknown table type {type}");
		}
	}

	public bool SupportsMerging(TableType type) => _tables.TryGetValue(type, out IDataStoreMergeTable? table) && table.SupportsMerging;

	public Task<bool> MergeAsync(TableType type, KeyspaceId keyspace, string prefix, DataStorePartitionKey key, byte[] payload, CancellationToken token)
	{
		if (!SupportsMerging(type))
		{
			throw new NotSupportedException($"Table {type} does not support merge imports.");
		}
		return _tables[type].MergeAsync(keyspace, prefix, key, payload, token);
	}

	public IEnumerable<TableType> GetTableTypes()
	{
		return _tables.Keys;
	}
}