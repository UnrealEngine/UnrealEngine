// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

internal partial class DataStoreTablePartition<TObjectType>
{
	// Receipt inventory checks must not renew physical retention or warm the foreground payload cache.
	internal async Task<DataStorePartitionValue?> ReadWithoutRefreshAsync(DataStorePartitionKey key, CancellationToken token)
	{
		using OperationScope operation = BeginOperation(touchIdle: false);
		await EnsureHydrationAsync(token, onRequestPath: false);
		DataStorePartitionValue? retained = await ReadRecordAsync(key, token);
		if (_tableLog.ReadRecentValueSupported && await _tableLog.ReadRecentValueAsync(key).WaitAsync(token) is byte[] recent)
		{
			return DecodeStoredValue(recent, retained?.IsFinalized ?? false, DateTime.UtcNow);
		}
		if (!retained.HasValue)
		{
			ThrowIfStateIncomplete(true);
		}
		return retained;
	}

	internal async Task<DataStoreMergeOutcome> MergeAsync(DataStorePartitionKey key, TObjectType incoming, CancellationToken token)
	{
		if (TObjectType.MergeCapabilities == DataStoreMergeCapabilities.None)
		{
			throw new NotSupportedException("This table does not support merge imports.");
		}
		using OperationScope operation = BeginOperation(touchIdle: false);
		await EnsureHydrationAsync(token, onRequestPath: false);
		using IDisposable mutation = await _mutations.AcquireAsync(key, token);
		ThrowIfStateIncomplete(true);
		TObjectType? current = null;
		DataStorePartitionValue? retained = await ReadRecordAsync(key, token);
		if (retained.HasValue)
		{
			TObjectType.Deserialize(retained.Value.GetFirstRow(), out TObjectType record);
			current = TObjectType.WithStorageState(record, retained.Value.IsFinalized);
		}
		bool combinedWriteRequired = false;
		// Observe acknowledged pending writes, including tombstones, without calling a use-refresh path.
		// A later write in another pod may still race this comparison; this is deliberately not a CAS.
		if (_tableLog.ReadRecentValueSupported && await _tableLog.ReadRecentValueAsync(key).WaitAsync(token) is byte[] recent)
		{
			TObjectType.Deserialize(recent, out TObjectType record);
			record = TObjectType.WithStorageState(record, retained?.IsFinalized ?? false);
			DataStoreMergeResult<TObjectType> combined = TObjectType.Merge(current, record);
			// Persist metadata joined from both observations unless either already contains the complete result.
			combinedWriteRequired = combined.WriteRequired && TObjectType.Merge(record, combined.Record).WriteRequired;
			current = combined.Record;
		}
		DataStoreMergeResult<TObjectType> merged = TObjectType.Merge(current, incoming);
		if (!combinedWriteRequired && !merged.WriteRequired)
		{
			return DataStoreMergeOutcome.NoOp;
		}
		byte[] payload = TObjectType.Serialize(merged.Record);
		bool finalized = TObjectType.ReadStorageState(payload, true).IsFinalized;
		using BlockPartitionStore.WriteReservation? admission = _store is BlockPartitionStore block ? await block.ReserveWriteAsync(key, payload, token) : null;
		await InsertIntoLogAsync(key, payload, token);
		// Imports preserve source use evidence. Dependency keepalive belongs to genuine local use.
		UpsertRecord(key, new DataStorePartitionValue(payload, finalized), admission: admission);
		return current.HasValue ? DataStoreMergeOutcome.Updated : DataStoreMergeOutcome.Inserted;
	}
}
