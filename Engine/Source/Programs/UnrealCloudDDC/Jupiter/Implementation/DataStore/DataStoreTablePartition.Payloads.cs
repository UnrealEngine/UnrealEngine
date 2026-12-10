// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

internal partial class DataStoreTablePartition<TObjectType>
{
	private static DataStorePartitionValue DecodeStoredValue(byte[] payload, bool legacyFinalized, DateTime written)
		=> new(payload, TObjectType.ReadStorageState(payload, legacyFinalized).IsFinalized, written);

	private static bool IsVisible(DataStorePartitionValue value)
		=> !value.IsDeleted() && (TObjectType.MergeCapabilities == DataStoreMergeCapabilities.None
			|| !TObjectType.ReadStorageState(value.GetFirstRow(), value.IsFinalized).IsDeleted);

	private DataStorePartitionValue? VisibleValue(DataStorePartitionValue value, bool throwOnIncompleteState)
	{
		if (TObjectType.MergeCapabilities == DataStoreMergeCapabilities.None || IsVisible(value))
		{
			return value;
		}
		ThrowIfStateIncomplete(throwOnIncompleteState);
		return null;
	}

	private async ValueTask<bool> IsVisibleKeyAsync(DataStorePartitionKey key, CancellationToken token)
	{
		if (TObjectType.MergeCapabilities == DataStoreMergeCapabilities.None)
		{
			return true;
		}
		if (_store is CompactPartitionStore compact)
		{
			long length = compact.GetPayloadLength(key);
			if (!TObjectType.MayContainTombstone(length))
			{
				return length >= 0;
			}
		}
		if (_store is BlockPartitionStore)
		{
			using BlockPartitionStore.ReadLease? read = CapturePagedRead(key);
			return read != null && (read.IsFinalized || !TObjectType.MayContainTombstone(read.Length)
				|| IsVisible(await read.ReadAsync(false, token)));
		}
		return TryReadRecord(key, out DataStorePartitionValue value) && IsVisible(value);
	}

	private BlockPartitionStore.ReadLease? CapturePagedRead(DataStorePartitionKey key)
	{
		BlockPartitionStore store;
		do
		{
			store = (BlockPartitionStore)_store;
			BlockPartitionStore.ReadLease? read = store.CaptureRead(key);
			if (read != null)
			{
				return read;
			}
		} while (!ReferenceEquals(store, _store));
		return null;
	}

	private ValueTask<DataStorePartitionValue?> ReadRecordAsync(DataStorePartitionKey key, CancellationToken token)
		=> ReadRecordAsync(key, false, token);

	private async ValueTask<DataStorePartitionValue?> ReadRecordAsync(DataStorePartitionKey key, bool forMerge, CancellationToken token)
	{
		if (_store is not BlockPartitionStore { UsesPayloadFiles: true })
		{
			return TryReadRecord(key, out DataStorePartitionValue value) ? value : null;
		}
		using BlockPartitionStore.ReadLease? read = CapturePagedRead(key);
		return read != null ? await (forMerge ? read.ReadForMergeAsync(token) : read.ReadAsync(false, token)) : null;
	}

	internal Task<PartitionReadResult> FindRecordAsync(DataStorePartitionKey key, bool consistentRead, bool throwOnIncompleteState, bool includePayload, CancellationToken token)
		=> FindRecordAsync(key, consistentRead, throwOnIncompleteState, includePayload, refreshLifetime: true, token);

	internal async Task<PartitionReadResult> FindRecordAsync(DataStorePartitionKey key, bool consistentRead, bool throwOnIncompleteState, bool includePayload, bool refreshLifetime, CancellationToken token)
	{
		if (_store is not BlockPartitionStore { UsesPayloadFiles: true })
		{
			return new(await FindResidentAsync(key, consistentRead, throwOnIncompleteState, refreshLifetime, token), null);
		}
		using OperationScope operation = BeginOperation();
		bool consistent = consistentRead && _tableLog.ReadRecentValueSupported;
		Task<byte[]?> recentTask = consistent ? _tableLog.ReadRecentValueAsync(key) : Task.FromResult<byte[]?>(null);
		await EnsureHydrationAsync(token);
		token.ThrowIfCancellationRequested();
		BlockPartitionStore.ReadLease? captured = CapturePagedRead(key);
		RefreshWork? refresh = null;
		try
		{
			if (refreshLifetime && captured != null && captured.IsFinalized && (ShouldRefresh(captured.LastLogWriteTimeUtc) || HasFailedRefresh(key)))
			{
				captured.Dispose();
				captured = null;
				lock (_swapLock)
				{
					// Reserve retention protection atomically with selection, before doing any cold I/O.
					captured = CapturePagedRead(key);
					if (captured != null && captured.IsFinalized && (ShouldRefresh(captured.LastLogWriteTimeUtc) || HasFailedRefresh(key))
						&& (!_pendingRefreshes.TryGetValue(key, out RefreshWork? existing) || existing.Generation != _refreshGeneration))
					{
						refresh = new(this, key, _refreshGeneration, consistent ? recentTask : null);
						_pendingRefreshes[key] = refresh;
						Interlocked.Increment(ref _inFlightOperations);
					}
				}
			}
			if (_backgroundRefreshEnabled && refresh != null)
			{
				if (!_refreshService!.TryEnqueue(refresh))
				{
					refresh.Dispose();
				}
				refresh = null; // Ownership moved to the worker, or admission released it.
			}
			byte[]? recent = await recentTask.WaitAsync(token);
			if (!_backgroundRefreshEnabled && refresh != null)
			{
				await RefreshAsync(key, token, refresh, knownRecentValue: recent);
			}
			if (recent != null)
			{
				if (TObjectType.ReadStorageState(recent, captured?.IsFinalized ?? false).IsDeleted)
				{
					ThrowIfStateIncomplete(throwOnIncompleteState);
					return default;
				}
				bool finalized = TObjectType.ReadStorageState(recent, captured?.IsFinalized ?? false).IsFinalized;
				return includePayload ? new(new DataStorePartitionValue(recent, finalized), null)
					: new(null, new PartitionRecordMetadata(recent.AsMemory(0, Math.Min(recent.Length, TObjectType.PayloadHeaderLength)), recent.Length, DateTime.UtcNow, finalized));
			}
			if (captured == null)
			{
				ThrowIfStateIncomplete(throwOnIncompleteState);
				return default;
			}
			if (!captured.IsFinalized && TObjectType.MayContainTombstone(captured.Length))
			{
				DataStorePartitionValue value = await captured.ReadAsync(false, token);
				if (!IsVisible(value))
				{
					ThrowIfStateIncomplete(throwOnIncompleteState);
					return default;
				}
				return includePayload ? new(value, null) : new(null, captured.Metadata);
			}
			return includePayload ? new(await captured.ReadAsync(true, token), null) : new(null, captured.Metadata);
		}
		finally
		{
			captured?.Dispose();
			refresh?.Dispose();
		}
	}
}
