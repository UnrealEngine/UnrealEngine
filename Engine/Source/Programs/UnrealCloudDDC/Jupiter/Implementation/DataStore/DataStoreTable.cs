// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.DataStore;

public class DataStoreTable<TObjectType> : IDataStoreTable<TObjectType> where TObjectType : struct, IDataStoreTableObject<TObjectType>
{
	private readonly IServiceProvider _provider;
	private readonly TableType _typeName;
	private readonly Func<KeyspaceId, string, TObjectType, CancellationToken, Task>? _onObjectWritten;
	private readonly PartitionStoreSelection _storeSelection;

	private readonly ConcurrentDictionary<KeyspaceId, ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>>> _partitions = new ConcurrentDictionary<KeyspaceId, ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>>>();
	private readonly IDataStoreTableLogService _tableLogService;

	public DataStoreTable(IServiceProvider provider, TableType typeName, Func<KeyspaceId, string, TObjectType, CancellationToken, Task>? onObjectWritten = null)
	{
		_provider = provider;
		_typeName = typeName;
		_onObjectWritten = onObjectWritten;

		_tableLogService = _provider.GetRequiredService<IDataStoreTableLogService>();
		DataStoreSettings settings = _provider.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue;
		_storeSelection = PartitionStoreSelection.Resolve(settings, TObjectType.HasSortKey());
		_provider.GetService<BlockMaintenanceService>()?.RecordEngine(typeName.ToString(), _storeSelection.Engine.ToString());
		_provider.GetService<ILogger<DataStoreTable<TObjectType>>>()?.LogInformation(
			"DataStore {Table} selected {Engine}; Compact enabled {CompactEnabled}, Block enabled {BlockEnabled}, sort key {HasSortKey}. Engine and layout require restart to change.",
			typeName, _storeSelection.Engine, settings.CompactPartitionsEnabled, settings.BlockPartitions.Enabled, TObjectType.HasSortKey());
	}

	public async Task InsertAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, TObjectType record, bool isFinalized, CancellationToken cancellationToken)
	{
		ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>> partitions = GetPartitionsForKeyspace(keyspace);
		DataStoreTablePartition<TObjectType> partition = partitions.GetOrAdd(prefix, _ => new DataStoreTablePartition<TObjectType>(_provider, keyspace, _typeName, prefix, _storeSelection, _onObjectWritten));

		await partition.InsertAsync(key, record, isFinalized, cancellationToken);
	}

	public async Task<DataStoreMergeOutcome> MergeAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, TObjectType record, CancellationToken cancellationToken)
	{
		DataStoreTablePartition<TObjectType> partition = await GetPartitionForPrefixAsync(keyspace, prefix, cancellationToken);
		return await partition.MergeAsync(key, TObjectType.WithStorageState(record, true), cancellationToken);
	}

	internal async Task<DataStorePartitionValue?> ReadWithoutRefreshAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, CancellationToken token)
	{
		DataStoreTablePartition<TObjectType> partition = await GetPartitionForPrefixAsync(keyspace, prefix, token);
		return await partition.ReadWithoutRefreshAsync(key, token);
	}

	public async Task<bool> EnsureRefreshAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, CancellationToken cancellationToken, bool onRequestPath = true)
	{
		DataStoreTablePartition<TObjectType> partition = await GetPartitionForPrefixAsync(keyspace, prefix, cancellationToken);
		return await partition.EnsureRefreshAsync(key, cancellationToken, onRequestPath);
	}

	Task<bool> IDataStoreTable<TObjectType>.EnsureRefreshAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, bool onRequestPath, CancellationToken cancellationToken)
		=> EnsureRefreshAsync(keyspace, prefix, key, cancellationToken, onRequestPath);

	/// <summary>
	/// Looks up a key. <paramref name="throwOnIncompleteState"/> opts in to a throw rather than a miss when the partition
	/// is known to be missing part of its log, see <see cref="DataStoreTablePartition{TObjectType}.FindAsync"/>.
	/// </summary>
	public async Task<DataStorePartitionValue?> FindAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, bool consistentRead = false, bool throwOnIncompleteState = false, CancellationToken cancellationToken = default(CancellationToken))
	{
		DataStoreTablePartition<TObjectType> partition = await GetPartitionForPrefixAsync(keyspace, prefix, cancellationToken);
		DataStorePartitionValue? value = await partition.FindAsync(key, consistentRead: consistentRead, throwOnIncompleteState: throwOnIncompleteState, cancellationToken);
		return value;
	}

	async Task<DataStoreRecordView> IDataStoreTable<TObjectType>.FindAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key,
		bool consistentRead, bool throwOnIncompleteState, bool includePayload, bool refresh, CancellationToken cancellationToken)
	{
		if (TObjectType.HasSortKey())
		{
			throw new NotSupportedException("Record operations require a table without sort keys.");
		}
		DataStoreTablePartition<TObjectType> partition = await GetPartitionForPrefixAsync(keyspace, prefix, cancellationToken);
		PartitionReadResult result = await partition.FindRecordAsync(key, consistentRead, throwOnIncompleteState, includePayload, refresh, cancellationToken);
		if (result.Metadata is PartitionRecordMetadata metadata)
		{
			return DataStoreRecordView.FromMetadata(metadata.Header, metadata.PayloadLength, metadata.IsFinalized);
		}
		if (result.Value is DataStorePartitionValue value)
		{
			return DataStoreRecordView.FromPayload(value.GetFirstRow(), value.IsFinalized);
		}
		return default;
	}

	private ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>> GetPartitionsForKeyspace(KeyspaceId keyspace)
	{
		ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>> partitions = _partitions.GetOrAdd(keyspace, _ => new ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>>());
		return partitions;
	}

	private Task<DataStoreTablePartition<TObjectType>> GetPartitionForPrefixAsync(KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>> partitions = GetPartitionsForKeyspace(keyspace);

		if (cancellationToken.IsCancellationRequested)
		{
			throw new TaskCanceledException();
		}

		DataStoreTablePartition<TObjectType> partition = partitions.GetOrAdd(prefix, _ => new DataStoreTablePartition<TObjectType>(_provider, keyspace, _typeName, prefix, _storeSelection, _onObjectWritten));
		return Task.FromResult(partition);
	}

	public IEnumerable<KeyspaceId> GetKeyspacesAsync(CancellationToken cancellationToken)
	{
		foreach (KeyValuePair<KeyspaceId, ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>>> partition in _partitions)
		{
			if (cancellationToken.IsCancellationRequested)
			{
				yield break;
			}

			foreach (KeyValuePair<string, DataStoreTablePartition<TObjectType>> prefix in partition.Value)
			{
				if (!prefix.Value.IsEmpty)
				{
					// keyspace has some data present so its valid
					yield return partition.Key;
					break;
				}
			}
		}
	}

	public IEnumerable<string> GetPrefixesForNamespaceAsync(KeyspaceId keyspace, CancellationToken cancellationToken)
	{
		ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>> partitions = GetPartitionsForKeyspace(keyspace);

		foreach (string prefix in partitions.Keys)
		{
			if (cancellationToken.IsCancellationRequested)
			{
				yield break;
			}
			yield return prefix;
		}
	}

	public async Task IncrementallyHydrateTableByTypeAsync(KeyspaceId keyspace, string prefix, DataStoreSegmentId segmentId, CancellationToken cancellationToken)
	{
		DataStoreTablePartition<TObjectType> partition = await GetPartitionForPrefixAsync(keyspace, prefix, cancellationToken);
		await partition.IncrementallyHydrateAsync(segmentId, cancellationToken);
	}

	public async Task HydratePrefixAsync(KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		DataStoreTablePartition<TObjectType> partition = await GetPartitionForPrefixAsync(keyspace, prefix, cancellationToken);
		// the reconcile deliberately hydrating up front, not a request waiting on a cold partition
		await partition.EnsureHydrationAsync(cancellationToken, onRequestPath: false);
	}

	public async IAsyncEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> EnumerateRecordsAsync(KeyspaceId keyspace, string prefix, [EnumeratorCancellation] CancellationToken cancellationToken)
	{
		DataStoreTablePartition<TObjectType> partition = await GetPartitionForPrefixAsync(keyspace, prefix, cancellationToken);
		await foreach ((DataStorePartitionKey key, DataStorePartitionValue p) in partition.EnumerateRecordsAsync(cancellationToken))
		{
			yield return (key, p);
		}
	}

	/// <summary>Scans record keys without copying their payloads.</summary>
	public async IAsyncEnumerable<DataStorePartitionKey> EnumerateKeysAsync(KeyspaceId keyspace, string prefix, [EnumeratorCancellation] CancellationToken cancellationToken)
	{
		DataStoreTablePartition<TObjectType> partition = await GetPartitionForPrefixAsync(keyspace, prefix, cancellationToken);
		await foreach (DataStorePartitionKey key in partition.EnumerateKeysAsync(cancellationToken))
		{
			yield return key;
		}
	}

	public async Task DeleteAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, CancellationToken cancellationToken)
	{
		DataStoreTablePartition<TObjectType> partition = await GetPartitionForPrefixAsync(keyspace, prefix, cancellationToken);
		await partition.DeleteAsync(key, cancellationToken);
	}

	public async Task<long> DropKeyspaceAsync(KeyspaceId keyspace, CancellationToken cancellationToken)
	{
		if (_partitions.Remove(keyspace, out ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>>? value))
		{
			long totalCountOfEntriesDropped = 0;
			foreach (DataStoreTablePartition<TObjectType> partition in value.Values)
			{
				long countOfEntries = await partition.DropPartitionAsync(cancellationToken);
				Interlocked.Add(ref totalCountOfEntriesDropped, countOfEntries);
			}

			await _tableLogService.DropKeyspaceAsync(keyspace, cancellationToken);

			return totalCountOfEntriesDropped;
		}

		return 0;
	}

	public async Task<long> DropPrefixAsync(KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		DataStoreTablePartition<TObjectType> partition = await GetPartitionForPrefixAsync(keyspace, prefix, cancellationToken);
		return await partition.DropPartitionAsync(cancellationToken);
	}

	public async Task RunGarbageCollectionAsync(KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>> partitions = GetPartitionsForKeyspace(keyspace);
		if (!partitions.TryGetValue(prefix, out DataStoreTablePartition<TObjectType>? partition))
		{
			// Nothing resident means there is no in-memory state that could reference a collected segment, but the
			// segments themselves still need to age out - so GC the log directly.
			await _tableLogService.GetLogFor(keyspace, _typeName, prefix).RunGarbageCollectionAsync(cancellationToken);
			return;
		}

		await partition.RunGarbageCollectionAsync(cancellationToken);
	}

	/// <summary>
	/// Rebuilds one partition if it has collected segments waiting, mirroring <see cref="RunGarbageCollectionAsync"/>
	/// in only acting on partitions that already exist - materializing one here would hydrate the whole thing to
	/// correct resident state that is not resident.
	/// </summary>
	public async Task<bool> RebuildPrefixIfPendingAsync(KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>> partitions = GetPartitionsForKeyspace(keyspace);
		if (!partitions.TryGetValue(prefix, out DataStoreTablePartition<TObjectType>? partition))
		{
			return false;
		}

		return await partition.RebuildIfPendingAsync(cancellationToken);
	}

	/// <summary>
	/// Every partition of this table with a rebuild owed. Walked by the scheduled rebuild pass and by the pending
	/// gauges, so it never materializes a partition and never touches one with nothing pending.
	/// </summary>
	public IEnumerable<PendingRebuild> GetPendingRebuilds()
	{
		foreach (ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>> keyspace in _partitions.Values)
		{
			foreach (DataStoreTablePartition<TObjectType> partition in keyspace.Values)
			{
				PendingRebuild? pending = partition.GetPendingRebuild();
				if (pending.HasValue)
				{
					yield return pending.Value;
				}
			}
		}
	}

	/// <summary>Discover scheduled work without creating or hydrating any partition.</summary>
	public IEnumerable<PendingPartitionMaintenance> GetPendingMaintenance()
	{
		foreach (ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>> keyspace in _partitions.Values)
		{
			foreach (DataStoreTablePartition<TObjectType> partition in keyspace.Values)
			{
				PendingPartitionMaintenance? pending = partition.GetPendingMaintenance();
				if (pending.HasValue)
				{
					yield return pending.Value;
				}
			}
		}
	}

	/// <summary>Run the current work for an existing partition; stale candidates never create a partition.</summary>
	public Task<PartitionMaintenanceOutcome> MaintainPrefixAsync(KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		if (!_partitions.TryGetValue(keyspace, out ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>>? partitions)
			|| !partitions.TryGetValue(prefix, out DataStoreTablePartition<TObjectType>? partition))
		{
			return Task.FromResult(PartitionMaintenanceOutcome.Skipped);
		}
		return partition.MaintainAsync(cancellationToken);
	}

	public async Task<bool> DehydratePrefixIfIdleAsync(KeyspaceId keyspace, string prefix, TimeSpan idleThreshold, CancellationToken cancellationToken)
	{
		// Only act on partitions that already exist - we must never materialize (and thus hydrate) a partition just to check it.
		ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>> partitions = GetPartitionsForKeyspace(keyspace);
		if (!partitions.TryGetValue(prefix, out DataStoreTablePartition<TObjectType>? partition))
		{
			return false;
		}

		return await partition.TryDehydrateIfIdleAsync(idleThreshold, cancellationToken);
	}

	public bool IsPrefixHydrated(KeyspaceId keyspace, string prefix)
	{
		ConcurrentDictionary<string, DataStoreTablePartition<TObjectType>> partitions = GetPartitionsForKeyspace(keyspace);
		if (!partitions.TryGetValue(prefix, out DataStoreTablePartition<TObjectType>? partition))
		{
			return false;
		}

		return partition.IsHydrated;
	}
}
