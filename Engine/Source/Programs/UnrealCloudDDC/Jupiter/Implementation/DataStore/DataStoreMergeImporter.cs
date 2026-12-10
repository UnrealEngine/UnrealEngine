// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Controllers;
using Jupiter.Implementation;

namespace Jupiter.DataStore;

/// <summary>Imports complete segments into regional logs and records local completion receipts.</summary>
public sealed class DataStoreMergeImporter : IDisposable
{
	internal const int MaxBatchRecords = 64;
	internal const int MaxBatchBytes = 256 * 1024;
	// Reserve space for the CB envelope, keys, field names and native record normalization.
	private const int BatchEnvelopeBytes = 32;
	private const int BatchEntryOverheadBytes = 128;
	private readonly IDataStoreTableService _tables;
	private readonly DataStoreTable<DataStoreImportReceipt> _receipts;
	private readonly DataStoreMutationLock _partitions = new();
	private readonly ILeaderElection? _election;

	public DataStoreMergeImporter(IDataStoreTableService tables, ILeaderElection? election = null)
	{
		_tables = tables;
		_receipts = tables.GetLocalTableByType<DataStoreImportReceipt>();
		_election = election;
	}

	internal bool SupportsTable(TableType type) => _tables.SupportsMerging(type);

	/// <summary>Returns true only for a newly completed segment, including one containing only merge no-ops.</summary>
	/// <remarks>The callback runs for each acknowledged record, before the receipt, while holding the partition lease. Remote records are acknowledged in batches. It must not reenter this importer.</remarks>
	public async Task<bool> ImportAsync(string source, DataStoreSegmentReplicationLogEvent segment,
		Func<FileInfo, CancellationToken, Task<bool>> download, Action<DataStoreMergeOutcome>? onRecordMerged, CancellationToken cancellationToken)
	{
		ArgumentException.ThrowIfNullOrEmpty(source);
		if (!SupportsTable(segment.Type))
		{
			throw new NotSupportedException("This table does not support merge imports.");
		}
		DataStorePartitionKey partition = DataStoreImportReceipt.CreateKey(segment.Type.ToString(), segment.Keyspace.ToString(), segment.Prefix);
		using IDisposable lease = await _partitions.AcquireAsync(partition, cancellationToken);
		CheckLeadership(cancellationToken);
		DataStorePartitionKey receiptKey = DataStoreImportReceipt.CreateKey(source, segment.Type.ToString(), segment.Keyspace.ToString(), segment.Prefix, segment.SegmentId.ToString());
		string receiptPrefix = receiptKey.ToString()[..2];
		DataStorePartitionValue? receipt = await _receipts.ReadWithoutRefreshAsync(segment.Keyspace, receiptPrefix, receiptKey, cancellationToken);
		if (receipt.HasValue && !receipt.Value.IsDeleted())
		{
			DataStoreImportReceipt.Deserialize(receipt.Value.GetFirstRow(), out DataStoreImportReceipt completion);
			if (completion.IsCheckpoint)
			{
				throw new InvalidDataException("Expected a segment completion receipt, found a replication checkpoint.");
			}
			return false;
		}
		FileInfo temporary = new(Path.Combine(Path.GetTempPath(), $"datastore-merge-{Guid.NewGuid():N}.bulk"));
		try
		{
			if (!await download(temporary, cancellationToken))
			{
				return false;
			}
			temporary.Refresh();
			if (segment.Size < CbObjectStreamHeader.HeaderSize || temporary.Length != segment.Size)
			{
				throw new InvalidDataException("Downloaded DataStore segment does not match its advertised size.");
			}
			await using FileStream stream = new(temporary.FullName, FileMode.Open, FileAccess.Read, FileShare.Read, 65536, FileOptions.Asynchronous | FileOptions.SequentialScan);
			await using DataStoreObjectStreamReader reader = new(stream, 65536, segment.Keyspace, segment.Type, segment.Prefix, segment.SegmentId);
			List<(DataStorePartitionKey Key, byte[] Payload)> batch = new();
			int batchBytes = BatchEnvelopeBytes;
			async Task MergeBatchAsync()
			{
				CheckLeadership(cancellationToken);
				await _tables.MergeAsync(segment.Type, segment.Keyspace, segment.Prefix, batch, onRecordMerged,
					() => CheckLeadership(cancellationToken), cancellationToken);
				batch.Clear();
				batchBytes = BatchEnvelopeBytes;
				CheckLeadership(cancellationToken);
			}
			await foreach ((DataStorePartitionKey key, byte[] payload) in reader.GetCompleteObjectBuffersAsync(cancellationToken))
			{
				CheckLeadership(cancellationToken);
				// The reader rejects records over 64 KiB, so every supported record fits in an empty batch.
				if (batch.Count > 0 && batchBytes + payload.Length + BatchEntryOverheadBytes > MaxBatchBytes)
				{
					await MergeBatchAsync();
				}
				batch.Add((key, payload));
				batchBytes += payload.Length + BatchEntryOverheadBytes;
				if (batch.Count == MaxBatchRecords)
				{
					await MergeBatchAsync();
				}
			}
			if (batch.Count > 0)
			{
				await MergeBatchAsync();
			}
			CheckLeadership(cancellationToken);
			// Each merge awaited its normal log/Redis acknowledgement. No object-store flush barrier is required.
			await _receipts.InsertAsync(segment.Keyspace, receiptPrefix, receiptKey, new(), true, cancellationToken);
			return true;
		}
		finally
		{
			File.Delete(temporary.FullName);
		}
	}

	private void CheckLeadership(CancellationToken token)
	{
		token.ThrowIfCancellationRequested();
		if (_election != null && !_election.IsThisInstanceLeader())
		{
			throw new OperationCanceledException("DataStore merge importer lost leadership.", token);
		}
	}

	public void Dispose() => _partitions.Dispose();
}
