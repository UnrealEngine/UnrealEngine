// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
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
	/// <summary>Returns the record operations for the registered type.</summary>
	IDataStoreTable<T> GetTableByType<T>() where T : struct, IDataStoreTableObject<T>;

	/// <summary>Returns a local engine for receipt reads, scans, bulk deletion and lifecycle work.</summary>
	DataStoreTable<T> GetLocalTableByType<T>() where T : struct, IDataStoreTableObject<T>;

	/// <summary>Whether this process owns the registered table engine and lifecycle.</summary>
	bool IsLocal(TableType type);

	/// <summary>Rejects local engine or log access for unknown or remotely owned tables.</summary>
	void RequireLocal(TableType type);

	/// <summary>Whether the registered record type supports merge imports.</summary>
	bool SupportsMerging(TableType type);

	/// <summary>Merge an ordered batch through its registered table and report each acknowledged record.</summary>
	/// <remarks>A failure can leave an applied prefix. checkCanMerge runs before each local merge or remote request. Each validated remote response reports all its outcomes before checking whether more work may begin.</remarks>
	Task MergeAsync(TableType type, KeyspaceId keyspace, string prefix, IReadOnlyList<(DataStorePartitionKey Key, byte[] Payload)> records,
		Action<DataStoreMergeOutcome>? onRecordMerged, Action? checkCanMerge, CancellationToken cancellationToken);

	/// <summary>
	/// Returns all known table types
	/// </summary>
	IEnumerable<TableType> GetKnownTableTypes();

	/// <summary>Table types whose engines and lifecycle are owned by this process.</summary>
	IEnumerable<TableType> GetLocalTableTypes();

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
	private readonly Dictionary<TableType, TableRegistration> _tables = new Dictionary<TableType, TableRegistration>();
	private readonly Dictionary<Type, TableType> _typeToName = new Dictionary<Type, TableType>();

	private IReferenceResolver? _referenceResolver = null;
	private IBlobService? _blobService = null;

	private sealed record TableRegistration(object Table, bool IsLocal, DataStoreMergeCapabilities MergeCapabilities,
		Func<KeyspaceId, string, IReadOnlyList<(DataStorePartitionKey Key, byte[] Payload)>, Action<DataStoreMergeOutcome>?, Action?, CancellationToken, Task> Merge);

	public DataStoreTableService(IServiceProvider provider)
	{
		_provider = provider;
		_tracer = provider.GetRequiredService<Tracer>();
		_logger = provider.GetRequiredService<ILogger<DataStoreTableService>>();

		DataStoreSettings settings = provider.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue;
		HashSet<TableType> remoteTables = settings.Enabled ? new HashSet<TableType>(settings.RemoteTables) : new HashSet<TableType>();

		AddTableOfType<DataStoreBlobRecord>(TableType.Blob);
		AddTableOfType<DataStoreCidRecord>(TableType.Cid);
		AddTableOfType<DataStoreImportReceipt>(TableType.ImportReceipt, mustBeLocal: true);
		AddTableOfType<DataStoreRefRecord>(TableType.Ref, onRecordUpdated: OnRefWrittenAsync);
		foreach (TableType type in remoteTables)
		{
			GetRegistration(type);
		}

		_logger.LogInformation("DataStore table execution: local [{LocalTables}], remote [{RemoteTables}], endpoint {RemoteEndpoint}. Ownership and endpoint changes require restart.",
			string.Join(", ", GetLocalTableTypes()), string.Join(", ", remoteTables.Order()), remoteTables.Count == 0 ? null : settings.RemoteEndpoint!.AbsoluteUri);

		void AddTableOfType<T>(TableType type, bool mustBeLocal = false, Func<KeyspaceId, string, T, CancellationToken, Task>? onRecordUpdated = null) where T : struct, IDataStoreTableObject<T>
		{
			bool isLocal = !remoteTables.Contains(type);
			if (mustBeLocal && !isLocal)
			{
				throw new InvalidOperationException($"DataStore table {type} must execute locally.");
			}

			IDataStoreTable<T> table;
			if (isLocal)
			{
				table = new DataStoreTable<T>(_provider, type, onRecordUpdated);
			}
			else
			{
				table = ActivatorUtilities.CreateInstance<RemoteDataStoreTable<T>>(_provider, type);
			}

			_tables.Add(type, new TableRegistration(table, isLocal, T.MergeCapabilities, async (keyspace, prefix, records, onRecordMerged, checkCanMerge, cancellationToken) =>
			{
				IEnumerable<(DataStorePartitionKey Key, T Record)> DecodeRecords()
				{
					foreach ((DataStorePartitionKey key, byte[] payload) in records)
					{
						cancellationToken.ThrowIfCancellationRequested();
						T.Deserialize(payload, out T record);
						string? warning = T.GetImportWarning(record);
						if (warning != null)
						{
							_logger.LogWarning("Importing {TableType} record {Keyspace}/{Prefix}/{Key} with inconsistent source data: {Warning}", type, keyspace, prefix, key, warning);
						}
						yield return (key, T.WithStorageState(record, true));
					}
				}
				if (table is RemoteDataStoreTable<T> remote)
				{
					await MergeRemoteRecordsAsync(remote, keyspace, prefix, DecodeRecords().ToArray(), onRecordMerged, checkCanMerge, cancellationToken);
				}
				else
				{
					foreach ((DataStorePartitionKey key, T record) in DecodeRecords())
					{
						cancellationToken.ThrowIfCancellationRequested();
						checkCanMerge?.Invoke();
						DataStoreMergeOutcome outcome = await table.MergeAsync(keyspace, prefix, key, record, cancellationToken);
						onRecordMerged?.Invoke(outcome);
					}
				}
			}));
			_typeToName.Add(typeof(T), type);
		}
	}

	private static async Task MergeRemoteRecordsAsync<T>(RemoteDataStoreTable<T> remote, KeyspaceId keyspace, string prefix,
		(DataStorePartitionKey Key, T Record)[] records, Action<DataStoreMergeOutcome>? onRecordMerged, Action? checkCanMerge,
		CancellationToken cancellationToken) where T : struct, IDataStoreTableObject<T>
	{
		int offset = 0;
		int count = records.Length;
		while (offset < records.Length)
		{
			cancellationToken.ThrowIfCancellationRequested();
			checkCanMerge?.Invoke();
			count = Math.Min(count, records.Length - offset);
			DataStoreMergeOutcome[] outcomes;
			try
			{
				outcomes = await remote.MergeBatchAsync(keyspace, prefix, new ArraySegment<(DataStorePartitionKey Key, T Record)>(records, offset, count), cancellationToken);
			}
			catch (RemoteServiceException exception) when (exception.InnerException is OperationCanceledException && !cancellationToken.IsCancellationRequested && count > 1)
			{
				// Replays still read recent values. Shrink timed-out requests so slow records can make progress within the deadline.
				count = (count + 1) / 2;
				continue;
			}
			foreach (DataStoreMergeOutcome outcome in outcomes)
			{
				onRecordMerged?.Invoke(outcome);
			}
			offset += count;
		}
	}

	private async Task OnRefWrittenAsync(KeyspaceId keyspace, string prefix, DataStoreRefRecord record, CancellationToken cancellationToken)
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
				await using BlobContents blobContents = await _blobService.GetObjectAsync(ns, BlobId.FromIoHash(record.BlobHash), cancellationToken: cancellationToken);

				byte[] b = await blobContents.Stream.ReadAllBytesAsync(cancellationToken);
				payloadBytes = b.Length;
				cb = new CbObject(b);
			}
			else
			{
				cb = new CbObject(record.Blob);
			}

			_referenceResolver ??= _provider.GetRequiredService<IReferenceResolver>();

			ReferenceResolutionCollector collector = new();
			await foreach (ReferenceResolutionItem item in _referenceResolver.ResolveReferencesAsync(ns, cb, cancellationToken))
			{
				if (item.Kind == ReferenceResolutionKind.FoundBlob)
				{
					BlobId blobId = item.Blob;
					referencedBlobCount++;
					await GetTableByType<DataStoreBlobRecord>().EnsureRefreshAsync(DataStoreBlobIndex.GetKeyspace(ns, _provider.GetRequiredService<INamespacePolicyResolver>()), DataStoreBlobIndex.CalculatePrefix(blobId), DataStoreBlobRecord.GetPartitionKey(blobId), onRequestPath, cancellationToken);
				}
				else
				{
					collector.Add(item);
				}
			}
			// Preserve the existing best-effort policy: only incomplete traversal is reported as partial.
			outcome = collector.ToSummary().HasTraversalFailures ? "partial" : "success";
		}
		catch (OperationCanceledException exception) when (!cancellationToken.IsCancellationRequested)
		{
			throw new RemoteServiceException("DataStore Ref dependency processing timed out.", exception);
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

	private Task HydrateTableByTypeAsync<T>(KeyspaceId keyspace, string prefix, CancellationToken cancellationToken) where T : struct, IDataStoreTableObject<T>
	{
		DataStoreTable<T> table = GetLocalTableByType<T>();
		return table.HydratePrefixAsync(keyspace, prefix, cancellationToken);
	}

	private Task IncrementallyHydrateTableByTypeAsync<T>(KeyspaceId keyspace, string prefix, DataStoreSegmentId segmentId, CancellationToken cancellationToken) where T : struct, IDataStoreTableObject<T>
	{
		DataStoreTable<T> table = GetLocalTableByType<T>();
		return table.IncrementallyHydrateTableByTypeAsync(keyspace, prefix, segmentId, cancellationToken);
	}

	public IDataStoreTable<T> GetTableByType<T>() where T : struct, IDataStoreTableObject<T>
		=> (IDataStoreTable<T>)_tables[_typeToName[typeof(T)]].Table;

	public DataStoreTable<T> GetLocalTableByType<T>() where T : struct, IDataStoreTableObject<T>
	{
		TableType type = _typeToName[typeof(T)];
		RequireLocal(type);
		return (DataStoreTable<T>)_tables[type].Table;
	}

	private TableRegistration GetRegistration(TableType type)
		=> _tables.TryGetValue(type, out TableRegistration? table) ? table : throw new ArgumentOutOfRangeException(nameof(type), type, "Unknown DataStore table.");

	public bool IsLocal(TableType type) => _tables.TryGetValue(type, out TableRegistration? table) && table.IsLocal;

	public void RequireLocal(TableType type)
	{
		if (!GetRegistration(type).IsLocal)
		{
			throw new NotSupportedException($"DataStore table {type} executes remotely; local table and log access is unavailable.");
		}
	}

	public async Task RunGarbageCollectionAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		Task GcTableByTypeAsync<T>(KeyspaceId k, string p, CancellationToken ct) where T : struct, IDataStoreTableObject<T>
		{
			DataStoreTable<T> table = GetLocalTableByType<T>();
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
			DataStoreTable<T> table = GetLocalTableByType<T>();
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
		if (IsLocal(TableType.Ref))
		{
			foreach (PendingRebuild pending in GetLocalTableByType<DataStoreRefRecord>().GetPendingRebuilds())
			{
				yield return pending;
			}
		}

		if (IsLocal(TableType.Blob))
		{
			foreach (PendingRebuild pending in GetLocalTableByType<DataStoreBlobRecord>().GetPendingRebuilds())
			{
				yield return pending;
			}
		}

		if (IsLocal(TableType.Cid))
		{
			foreach (PendingRebuild pending in GetLocalTableByType<DataStoreCidRecord>().GetPendingRebuilds())
			{
				yield return pending;
			}
		}
		if (IsLocal(TableType.ImportReceipt))
		{
			foreach (PendingRebuild pending in GetLocalTableByType<DataStoreImportReceipt>().GetPendingRebuilds())
			{
				yield return pending;
			}
		}
	}

	public IEnumerable<PendingPartitionMaintenance> GetPendingMaintenance()
	{
		if (IsLocal(TableType.Ref))
		{
			foreach (PendingPartitionMaintenance pending in GetLocalTableByType<DataStoreRefRecord>().GetPendingMaintenance())
			{
				yield return pending;
			}
		}
		if (IsLocal(TableType.Blob))
		{
			foreach (PendingPartitionMaintenance pending in GetLocalTableByType<DataStoreBlobRecord>().GetPendingMaintenance())
			{
				yield return pending;
			}
		}
		if (IsLocal(TableType.Cid))
		{
			foreach (PendingPartitionMaintenance pending in GetLocalTableByType<DataStoreCidRecord>().GetPendingMaintenance())
			{
				yield return pending;
			}
		}
		if (IsLocal(TableType.ImportReceipt))
		{
			foreach (PendingPartitionMaintenance pending in GetLocalTableByType<DataStoreImportReceipt>().GetPendingMaintenance())
			{
				yield return pending;
			}
		}
	}

	public Task<PartitionMaintenanceOutcome> MaintainPrefixAsync(TableType type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		switch (type)
		{
			case TableType.Ref:
				return GetLocalTableByType<DataStoreRefRecord>().MaintainPrefixAsync(keyspace, prefix, cancellationToken);
			case TableType.Blob:
				return GetLocalTableByType<DataStoreBlobRecord>().MaintainPrefixAsync(keyspace, prefix, cancellationToken);
			case TableType.Cid:
				return GetLocalTableByType<DataStoreCidRecord>().MaintainPrefixAsync(keyspace, prefix, cancellationToken);
			case TableType.ImportReceipt:
				return GetLocalTableByType<DataStoreImportReceipt>().MaintainPrefixAsync(keyspace, prefix, cancellationToken);
			default:
				throw new NotImplementedException($"Unknown table type {type}");
		}
	}

	public async Task<bool> DehydratePrefixIfIdleAsync(TableType type, KeyspaceId keyspace, string prefix, TimeSpan idleThreshold, CancellationToken cancellationToken)
	{
		Task<bool> DehydrateTableByTypeAsync<T>(KeyspaceId k, string p, CancellationToken ct) where T : struct, IDataStoreTableObject<T>
		{
			DataStoreTable<T> table = GetLocalTableByType<T>();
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
				return GetLocalTableByType<DataStoreRefRecord>().IsPrefixHydrated(keyspace, prefix);
			case TableType.Blob:
				return GetLocalTableByType<DataStoreBlobRecord>().IsPrefixHydrated(keyspace, prefix);
			case TableType.Cid:
				return GetLocalTableByType<DataStoreCidRecord>().IsPrefixHydrated(keyspace, prefix);
			case TableType.ImportReceipt:
				return GetLocalTableByType<DataStoreImportReceipt>().IsPrefixHydrated(keyspace, prefix);
			default:
				throw new NotImplementedException($"Unknown table type {type}");
		}
	}

	public bool SupportsMerging(TableType type)
		=> _tables.TryGetValue(type, out TableRegistration? table) && table.MergeCapabilities != DataStoreMergeCapabilities.None;

	public Task MergeAsync(TableType type, KeyspaceId keyspace, string prefix, IReadOnlyList<(DataStorePartitionKey Key, byte[] Payload)> records,
		Action<DataStoreMergeOutcome>? onRecordMerged, Action? checkCanMerge, CancellationToken cancellationToken)
	{
		if (!SupportsMerging(type))
		{
			throw new NotSupportedException($"Table {type} does not support merge imports.");
		}
		if (records.Count is < 1 or > DataStoreMergeImporter.MaxBatchRecords)
		{
			throw new ArgumentOutOfRangeException(nameof(records), "Invalid merge batch count.");
		}
		return GetRegistration(type).Merge(keyspace, prefix, records, onRecordMerged, checkCanMerge, cancellationToken);
	}

	public IEnumerable<TableType> GetKnownTableTypes() => _tables.Keys;

	public IEnumerable<TableType> GetLocalTableTypes() => _tables.Keys.Where(IsLocal);
}
